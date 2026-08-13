#include "display_import_service.hpp"
#include "import_boundary.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"
#include "prx_loader.hpp"
#include "scheduler.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace pb = psprecomp::baremetal;
namespace pc = psprecomp::cpu;
namespace pdisplay = psprecomp::display;
namespace pl = psprecomp::loadcore;
namespace pm = psprecomp::machine;
namespace pmem = psprecomp::memory;
namespace pruntime = psprecomp::runtime;

constexpr std::uint32_t kLoadAddress = 0x08804000U;
constexpr std::uint32_t kEntryAddress = 0x088040acU;
constexpr std::uint32_t kInitialStack = 0x09fff000U;
constexpr std::uint32_t kInitialReturnSentinel = 0x0badf00dU;
constexpr std::uint32_t kModuleStartCreateThreadReturn = 0x08804154U;
constexpr std::uint32_t kThreadManCreateThreadNid = 0x446d8de6U;
constexpr std::uint32_t kDisplaySetFrameBufNid = 0x289d82feU;
constexpr std::uint32_t kDisplayGetFrameBufNid = 0xeeda2e54U;
constexpr std::uint32_t kDisplayGetFramePerSecNid = 0x0dba6c4c4U;
constexpr std::uint32_t kDisplayWaitVblankStartNid = 0x984c27e7U;
constexpr std::uint32_t kGeEdramGetAddrNid = 0xe47e40e4U;
constexpr std::uint32_t kIoDevctlNid = 0x54f5fb11U;
constexpr std::uint32_t kIoOpenNid = 0x109f50bcU;
constexpr std::uint32_t kIoWriteNid = 0x42ec03acU;
constexpr std::uint32_t kIoCloseNid = 0x810c4bc3U;
constexpr std::uint32_t kIoGetstatNid = 0xace946e8U;
constexpr std::uint32_t kIoLseekNid = 0x27eb27b8U;
constexpr std::uint32_t kLoadExecExitGameNid = 0x05572a5fU;
constexpr std::uint32_t kSysMemAllocPartitionMemoryNid = 0x237dbd4fU;
constexpr std::uint32_t kSysMemGetBlockHeadAddrNid = 0x9d9a5ba1U;
constexpr std::uint32_t kThreadManGetSystemTimeWideNid = 0x82bc5777U;
constexpr std::uint32_t kThreadManTerminateThreadNid = 0x616403baU;
constexpr std::uint32_t kThreadManGetCurrentPriorityNid = 0x94aa61eeU;
constexpr std::uint32_t kThreadManStartThreadNid = 0xf475845dU;
constexpr std::uint32_t kSetFramebufSmallDataGp = 0x08827118U;
constexpr std::uint32_t kNewlibImpurePointerSlot = 0x0881f124U;
constexpr std::uint32_t kHarnessReent = 0x0882f000U;
constexpr std::uint32_t kHarnessStdoutFile = 0x0882f200U;
constexpr std::uint32_t kHarnessStderrFile = 0x0882f300U;
constexpr std::uint32_t kHostOutputFd = 3U;
constexpr std::uint32_t kHostErrorFd = 4U;
constexpr std::uint32_t kHarnessHeapBlockId = 0x100U;
constexpr std::uint32_t kHarnessHeapBase = 0x08840000U;
constexpr std::uint32_t kUpdateThreadId = 2U;
constexpr std::uint32_t kReschedThreadId = 3U;
constexpr std::uint32_t kHarnessSystemTimeLow = 0x00010000U;
constexpr std::uint32_t kHarnessSystemTimeHigh = 0U;

struct Fixture final {
  const char* name{};
  const char* path{};
  std::uint64_t size{};
  const char* sha256{};
  std::uint32_t display_stub{};
  std::uint32_t threadman_stub{};
};

bool pc_inside_loaded_image(const pb::LoadedPrx& loaded,
                            const std::uint32_t pc) {
  for (const auto& segment : loaded.segments) {
    const auto begin = static_cast<std::uint64_t>(segment.runtime_address);
    const auto end = begin + segment.size();
    if (begin <= pc && static_cast<std::uint64_t>(pc) + 4U <= end) {
      return true;
    }
  }
  return false;
}

class ImportOrEscapeBoundary final : public pc::InstructionBoundary {
 public:
  ImportOrEscapeBoundary(const pb::LoadedPrx& loaded,
                         pmem::MachineMemory& memory) noexcept
      : imports_(loaded), loaded_(loaded), memory_(memory) {}

  bool stop_before(const pc::CoreId core,
                   const pc::CpuState& state) noexcept override {
    escaped_ = false;
    if (core == pc::CoreId::Main) record(state);
    if (imports_.stop_before(core, state)) return true;
    if (core == pc::CoreId::Main && !pc_inside_loaded_image(loaded_, state.pc)) {
      escaped_ = true;
      return true;
    }
    return false;
  }

  [[nodiscard]] const pb::ImportLibrary* library() const noexcept {
    return imports_.library();
  }

  [[nodiscard]] std::size_t function_index() const noexcept {
    return imports_.function_index();
  }

  [[nodiscard]] std::uint32_t function_nid() const noexcept {
    return imports_.function_nid();
  }

  [[nodiscard]] bool escaped() const noexcept { return escaped_; }

  struct RingEntry final {
    std::uint32_t pc{};
    std::uint32_t word{};
  };

  [[nodiscard]] bool observed_word(const std::uint32_t pc,
                                   const std::uint32_t word) const noexcept {
    for (std::size_t i = 0U; i < ring_count_; ++i) {
      const auto index =
          (ring_next_ + ring_.size() - ring_count_ + i) % ring_.size();
      if (ring_[index].pc == pc && ring_[index].word == word) return true;
    }
    return false;
  }

 private:
  void record(const pc::CpuState& state) noexcept {
    pc::MemoryFault fault;
    std::uint32_t word{};
    static_cast<void>(memory_.cpu_read(state, pmem::CpuReadKind::Instruction,
                                       state.pc, 4U, word, fault));
    ring_[ring_next_] = {state.pc, word};
    ring_next_ = (ring_next_ + 1U) % ring_.size();
    if (ring_count_ < ring_.size()) ++ring_count_;
  }

  pb::PrxImportBoundary imports_;
  const pb::LoadedPrx& loaded_;
  pmem::MachineMemory& memory_;
  std::array<RingEntry, 64U> ring_{};
  std::size_t ring_next_{};
  std::size_t ring_count_{};
  bool escaped_{};
};

[[noreturn]] void fail(const std::string& message) {
  std::cerr << message << '\n';
  std::exit(1);
}

void check(const bool condition, const std::string& message) {
  if (!condition) fail(message);
}

std::vector<std::uint8_t> read_all(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  check(static_cast<bool>(input), "could not open fixture: " + path);
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(input)),
                                  std::istreambuf_iterator<char>());
  check(static_cast<bool>(input) || input.eof(),
        "could not read fixture: " + path);
  return bytes;
}

const pb::ImportLibrary& require_import(const pb::LoadedPrx& loaded,
                                        const std::string_view name) {
  const auto found =
      std::find_if(loaded.imports.begin(), loaded.imports.end(),
                   [&](const pb::ImportLibrary& value) {
                     return value.name == name;
                   });
  check(found != loaded.imports.end(),
        "missing import library: " + std::string(name));
  return *found;
}

std::uint32_t stub_at(const pb::ImportLibrary& library,
                      const std::size_t index) {
  return library.function_stubs + static_cast<std::uint32_t>(index * 8U);
}

std::string read_guest_string(pmem::MachineMemory& memory,
                              const pc::CpuState& state,
                              const std::uint32_t address) {
  std::string result;
  pc::MemoryFault fault;
  for (std::uint32_t offset = 0U; offset < 80U; ++offset) {
    std::uint32_t value{};
    check(memory.cpu_read(state, pmem::CpuReadKind::Data, address + offset, 1U,
                          value, fault),
          "could not read guest string: " + fault.message);
    if (value == 0U) return result;
    result.push_back(static_cast<char>(value & 0xffU));
  }
  fail("guest string was not terminated within the pinned bound");
}

void resume_from_import(pc::CpuState& state, const std::uint32_t return_value) {
  const auto link = state.read_gpr(31U);
  state.write_gpr(2U, return_value);
  state.pc = link;
  state.next_pc = link + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
}

void resume_from_import64(pc::CpuState& state, const std::uint32_t low,
                          const std::uint32_t high) {
  const auto link = state.read_gpr(31U);
  state.write_gpr(2U, low);
  state.write_gpr(3U, high);
  state.pc = link;
  state.next_pc = link + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
}

void launch_created_thread(pc::CpuState& state, const std::uint32_t entry,
                           const std::uint32_t args, const std::uint32_t argp,
                           const std::uint32_t gp) {
  state.pc = entry;
  state.next_pc = entry + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
  state.write_gpr(4U, args);
  state.write_gpr(5U, argp);
  state.write_gpr(28U, gp);
  state.write_gpr(29U, 0x09fbfff0U);
  state.write_gpr(31U, kInitialReturnSentinel);
}

void write_guest_word(pmem::MachineMemory& memory, const pc::CpuState& state,
                      const std::uint32_t address, const std::uint32_t value,
                      const std::string& message) {
  pc::MemoryFault fault;
  check(memory.cpu_write(state, address, value, 4U, fault),
        message + ": " + fault.message);
}

std::uint32_t read_guest_word(pmem::MachineMemory& memory,
                              const pc::CpuState& state,
                              const std::uint32_t address,
                              const std::string& message) {
  pc::MemoryFault fault;
  std::uint32_t value{};
  check(memory.cpu_read(state, pmem::CpuReadKind::Data, address, 4U, value,
                        fault),
        message + ": " + fault.message);
  return value;
}

void seed_minimal_stdout_file(pmem::MachineMemory& memory,
                              const pc::CpuState& state) {
  write_guest_word(memory, state, kNewlibImpurePointerSlot, kHarnessReent,
                   "could not seed _impure_ptr");
  write_guest_word(memory, state, kHarnessReent + 8U, kHarnessStdoutFile,
                   "could not seed _reent stdout pointer");
  write_guest_word(memory, state, kHarnessReent + 12U, kHarnessStderrFile,
                   "could not seed _reent stderr pointer");
  write_guest_word(memory, state, kHarnessStdoutFile + 8U, 0U,
                   "could not seed stdout _write member");
  write_guest_word(memory, state, kHarnessStdoutFile + 0x24U, 0U,
                   "could not seed stdout _write slot");
  write_guest_word(memory, state, kHarnessStderrFile + 0x24U, 0U,
                   "could not seed stderr _write slot");
}

void verify_display_inventory(const Fixture& fixture,
                              const pb::LoadedPrx& loaded) {
  const auto& display = require_import(loaded, "sceDisplay");
  check(display.function_nids.size() == 23U,
        std::string(fixture.name) + " sceDisplay import count drifted");
  check(display.function_stubs == fixture.display_stub,
        std::string(fixture.name) + " sceDisplay stub table drifted");
  check(display.function_nids[2U] == kDisplayGetFramePerSecNid &&
            display.function_nids[0U] == pruntime::kSceDisplaySetModeNid &&
            display.function_nids[6U] == kDisplaySetFrameBufNid &&
            display.function_nids[7U] == kDisplayGetFrameBufNid,
        std::string(fixture.name) + " sceDisplay NID order drifted");
  check(stub_at(display, 6U) == fixture.display_stub + 48U &&
            stub_at(display, 7U) == fixture.display_stub + 56U,
        std::string(fixture.name) + " Set/GetFrameBuf stubs drifted");
  check(!pruntime::display_import_supported(
            {display.name, kDisplayGetFramePerSecNid}) &&
            pruntime::display_import_supported(
                {display.name, pruntime::kSceDisplaySetModeNid}) &&
            pruntime::display_import_supported(
                {display.name, kDisplaySetFrameBufNid}) &&
            pruntime::display_import_supported(
                {display.name, kDisplayGetFrameBufNid}),
        std::string(fixture.name) +
            " display import-service support predicate drifted");
}

void verify_threadman_entry_boundaries(const Fixture& fixture,
                                       pb::LoadedPrx loaded) {
  auto memory = std::make_shared<pmem::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  auto adapter = pl::MemoryAdapter::create(memory);
  adapter->attach(loaded);
  adapter->seal();

  pc::CpuState main(pc::CoreId::Main, loaded.entry, pc::EntryContext::PspProcess);
  main.write_gpr(4U, 0U);
  main.write_gpr(5U, 0U);
  main.write_gpr(29U, kInitialStack);
  main.write_gpr(31U, kInitialReturnSentinel);
  pc::CpuState media_engine(pc::CoreId::MediaEngine);
  media_engine.runnable = false;
  pc::Interpreter interpreter;
  pc::CooperativeScheduler scheduler;
  pb::PrxImportBoundary boundary(loaded);

  const auto summary = scheduler.run(main, media_engine, *memory, interpreter,
                                     64U, pc::InstructionTiming{}, nullptr,
                                     &boundary);
  check(summary.reason == pc::StopReason::InstructionBoundary &&
            summary.instructions == 31U && main.pc == fixture.threadman_stub &&
            main.read_gpr(31U) == kModuleStartCreateThreadReturn,
        std::string(fixture.name) +
            " did not stop at the measured module_start ThreadMan boundary");
  const auto* library = boundary.library();
  check(library != nullptr && library->name == "ThreadManForUser" &&
            boundary.function_index() == 10U &&
            boundary.function_nid() == kThreadManCreateThreadNid &&
            !pruntime::display_import_supported(
                {library->name, boundary.function_nid()}),
        std::string(fixture.name) +
            " first import boundary is no longer the unhandled ThreadMan stub");
  check(read_guest_string(*memory, main, main.read_gpr(4U)) == "user_main" &&
            main.read_gpr(5U) == 0x08804000U &&
            main.read_gpr(6U) == 0x20U &&
            main.read_gpr(7U) == 0x40000U &&
            main.read_gpr(8U) == 0x80004000U,
        std::string(fixture.name) + " CreateThread ABI arguments drifted");

  resume_from_import(main, 1U);
  const auto next = scheduler.run(main, media_engine, *memory, interpreter, 8U,
                                  pc::InstructionTiming{}, nullptr, &boundary);
  check(next.reason == pc::StopReason::InstructionBoundary &&
            next.instructions == 4U && main.pc == fixture.threadman_stub + 8U &&
            main.read_gpr(31U) == 0x08804164U,
        std::string(fixture.name) +
            " did not reach the measured StartThread boundary");
  library = boundary.library();
  check(library != nullptr && library->name == "ThreadManForUser" &&
            boundary.function_index() == 11U &&
            boundary.function_nid() == kThreadManStartThreadNid &&
            main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
            main.read_gpr(6U) == 0U,
        std::string(fixture.name) + " StartThread import or ABI drifted");
}

void verify_setframebuf_reaches_runtime_display() {
  const Fixture fixture{"setframebuf.prx",
                        PSP_SETFRAMEBUF_PRX,
                        145370U,
                        "f1c5f25bc89d51b0ca8d51af38b7d01cdb913a51e7093fb0ca579c6a461f51f2",
                        0x0881c370U,
                        0x0881c5f0U};
  const auto bytes = read_all(fixture.path);
  auto loaded = pb::PrxImage::parse(bytes).load(kLoadAddress);
  auto memory = std::make_shared<pmem::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  auto adapter = pl::MemoryAdapter::create(memory);
  adapter->attach(loaded);
  adapter->seal();

  pc::CpuState main(pc::CoreId::Main, loaded.entry, pc::EntryContext::PspProcess);
  main.write_gpr(29U, kInitialStack);
  main.write_gpr(31U, kInitialReturnSentinel);
  seed_minimal_stdout_file(*memory, main);
  pc::CpuState media_engine(pc::CoreId::MediaEngine);
  media_engine.runnable = false;
  pc::Interpreter interpreter;
  pc::CooperativeScheduler scheduler;
  ImportOrEscapeBoundary boundary(loaded, *memory);
  pruntime::RuntimeDisplaySurface display;
  std::uint32_t created_entry{};

  for (std::size_t step = 0U; step < 16U; ++step) {
    const auto summary = scheduler.run(main, media_engine, *memory, interpreter,
                                       600000U, pc::InstructionTiming{},
                                       nullptr, &boundary);
    check(summary.reason == pc::StopReason::InstructionBoundary,
          "setframebuf.prx did not reach the next expected import boundary");
    const auto* library = boundary.library();
    check(library != nullptr, "setframebuf.prx boundary had no import library");
    if (library->name == "ThreadManForUser" &&
        boundary.function_nid() == kThreadManCreateThreadNid &&
        main.read_gpr(31U) == kModuleStartCreateThreadReturn) {
      created_entry = main.read_gpr(5U);
      check(read_guest_string(*memory, main, main.read_gpr(4U)) ==
                    "user_main" &&
                created_entry == 0x08804000U,
            "setframebuf.prx module_start CreateThread ABI drifted");
      resume_from_import(main, 1U);
    } else if (library->name == "ThreadManForUser" &&
               boundary.function_nid() == kThreadManStartThreadNid &&
               main.read_gpr(31U) == 0x08804164U) {
      check(main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
                main.read_gpr(6U) == 0U,
            "setframebuf.prx module_start StartThread ABI drifted");
      launch_created_thread(main, created_entry, main.read_gpr(5U),
                            main.read_gpr(6U), kSetFramebufSmallDataGp);
    } else if (library->name == "StdioForUser") {
      resume_from_import(
          main, static_cast<std::uint32_t>(boundary.function_index()));
    } else if (library->name == "IoFileMgrForUser" &&
               boundary.function_nid() == kIoDevctlNid) {
      check(read_guest_string(*memory, main, main.read_gpr(4U)) ==
                    "kemulator:" &&
                main.read_gpr(5U) == 0x3U,
            "setframebuf.prx unexpected IoDevctl before display setup");
      resume_from_import(main, 0x80010002U);
    } else if (library->name == "ThreadManForUser" &&
               boundary.function_nid() == kThreadManCreateThreadNid) {
      check(read_guest_string(*memory, main, main.read_gpr(4U)) ==
                "update_thread",
            "setframebuf.prx callback-thread CreateThread ABI drifted");
      resume_from_import(main, kUpdateThreadId);
    } else if (library->name == "ThreadManForUser" &&
               boundary.function_nid() == kThreadManStartThreadNid) {
      check(main.read_gpr(4U) == kUpdateThreadId,
            "setframebuf.prx callback-thread StartThread ABI drifted");
      resume_from_import(main, 0U);
    } else if (library->name == "sceGe_user" &&
               boundary.function_nid() == kGeEdramGetAddrNid) {
      resume_from_import(main, pmem::kVramPhysicalBase);
    } else if (library->name == "sceDisplay" &&
               boundary.function_nid() == pruntime::kSceDisplaySetModeNid) {
      const auto result = pruntime::service_display_import(
          {library->name, boundary.function_nid()}, main, *memory, display);
      const auto mode = display.display_mode_state();
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                main.read_gpr(4U) == 0U &&
                main.read_gpr(5U) == pdisplay::kPspVisibleWidth &&
                main.read_gpr(6U) == pdisplay::kPspVisibleHeight &&
                mode.mode == 0U && mode.width == pdisplay::kPspVisibleWidth &&
                mode.height == pdisplay::kPspVisibleHeight,
            "real sceDisplaySetMode import did not update runtime display");
      resume_from_import(main, main.read_gpr(2U));
    } else if (library->name == "sceDisplay" &&
               boundary.function_nid() == kDisplaySetFrameBufNid) {
      check(main.read_gpr(4U) == 0x44000000U && main.read_gpr(5U) == 512U &&
                main.read_gpr(6U) == 3U && main.read_gpr(7U) == 1U,
            "real pspDebugScreenInit SetFrameBuf ABI drifted");
      const auto result = pruntime::service_display_import(
          {library->name, boundary.function_nid()}, main, *memory, display);
      const auto pending = display.guest_framebuffer_state(
          pdisplay::DisplaySetBufferSync::NextFrame);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                pending.status == pdisplay::DisplayControllerStatus::Ok &&
                pending.state.has_value() &&
                pending.state->framebuffer_address == 0x44000000U &&
                pending.state->stride_pixels == 512U &&
                static_cast<std::uint32_t>(pending.state->pixel_format) == 3U,
            "real sceDisplaySetFrameBuf import did not update runtime display");
      resume_from_import(main, main.read_gpr(2U));
    } else if (library->name == "IoFileMgrForUser" &&
               boundary.function_nid() == kIoOpenNid) {
      check(read_guest_string(*memory, main, main.read_gpr(4U)) ==
                    "host0:/__testoutput.txt" &&
                main.read_gpr(5U) == 0x602U &&
                main.read_gpr(6U) == 0x1b6U &&
                main.read_gpr(31U) == 0x0880e098U,
            "first host-output freopen sceIoOpen ABI drifted");
      resume_from_import(main, kHostOutputFd);
      const auto next = scheduler.run(main, media_engine, *memory, interpreter,
                                      2000U, pc::InstructionTiming{}, nullptr,
                                      &boundary);
      const auto* next_library = boundary.library();
      const auto reached_heap =
          next.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && next_library != nullptr &&
          next_library->name == "SysMemUserForUser" &&
          boundary.function_nid() == kSysMemAllocPartitionMemoryNid &&
          main.read_gpr(31U) == 0x0880e29cU &&
          main.read_gpr(4U) == 2U && main.read_gpr(5U) == 0x0881d304U &&
          main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0x01500000U;
      check(reached_heap,
            "first host-output freopen did not reach pinned heap allocation");
      resume_from_import(main, kHarnessHeapBlockId);
      const auto head = scheduler.run(main, media_engine, *memory, interpreter,
                                      32U, pc::InstructionTiming{}, nullptr,
                                      &boundary);
      const auto* head_library = boundary.library();
      check(head.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && head_library != nullptr &&
                head_library->name == "SysMemUserForUser" &&
                boundary.function_nid() == kSysMemGetBlockHeadAddrNid &&
                main.read_gpr(31U) == 0x0880e2b4U &&
                main.read_gpr(4U) == kHarnessHeapBlockId,
            "heap allocation did not reach pinned GetBlockHeadAddr");
      resume_from_import(main, kHarnessHeapBase);
      const auto error_open = scheduler.run(
          main, media_engine, *memory, interpreter, 2000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* error_library = boundary.library();
      check(error_open.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && error_library != nullptr &&
                error_library->name == "IoFileMgrForUser" &&
                boundary.function_nid() == kIoOpenNid &&
                main.read_gpr(31U) == 0x0880e098U &&
                read_guest_string(*memory, main, main.read_gpr(4U)) ==
                    "host0:/__testerror.txt" &&
                main.read_gpr(5U) == 0x602U &&
                main.read_gpr(6U) == 0x1b6U,
            "heap setup did not reach pinned stderr freopen sceIoOpen");
      resume_from_import(main, kHostErrorFd);
      const auto priority = scheduler.run(
          main, media_engine, *memory, interpreter, 2000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* priority_library = boundary.library();
      check(priority.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && priority_library != nullptr &&
                priority_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManGetCurrentPriorityNid &&
                main.read_gpr(31U) == 0x08805500U,
            "stderr freopen did not reach pinned current-priority import");
      resume_from_import(main, 0x20U);
      const auto resched = scheduler.run(
          main, media_engine, *memory, interpreter, 32U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* resched_library = boundary.library();
      check(resched.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && resched_library != nullptr &&
                resched_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManCreateThreadNid &&
                main.read_gpr(31U) == 0x0880552cU &&
                read_guest_string(*memory, main, main.read_gpr(4U)) ==
                    "resched" &&
                main.read_gpr(5U) == 0x08804d70U &&
                main.read_gpr(6U) == 0x20U &&
                main.read_gpr(7U) == 0x1000U,
            "current-priority import did not reach pinned resched CreateThread");
      resume_from_import(main, kReschedThreadId);
      const auto system_time = scheduler.run(
          main, media_engine, *memory, interpreter, 80000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* time_library = boundary.library();
      check(system_time.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && time_library != nullptr &&
                time_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
                main.read_gpr(31U) == 0x08804de0U &&
                main.read_gpr(4U) == 0x0881ca28U &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
                main.read_gpr(7U) == 0x49U && main.read_gpr(8U) == 0x2bU &&
                main.read_gpr(9U) == 0x20U,
            "resched CreateThread did not reach pinned system-time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* terminate_library = boundary.library();
      check(terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && terminate_library != nullptr &&
                terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U,
            "system-time import did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto start = scheduler.run(main, media_engine, *memory, interpreter,
                                       1000U, pc::InstructionTiming{}, nullptr,
                                       &boundary);
      const auto* start_library = boundary.library();
      check(start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && start_library != nullptr &&
                start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U,
            "TerminateThread did not reach pinned resched StartThread");
      resume_from_import(main, 0U);
      const auto immediate_set = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* immediate_set_library = boundary.library();
      check(immediate_set.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && immediate_set_library != nullptr &&
                immediate_set_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplaySetFrameBufNid &&
                main.read_gpr(31U) == 0x088042f0U &&
                main.read_gpr(4U) == pmem::kVramPhysicalBase &&
                main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
                main.read_gpr(7U) == 0U,
            "resched StartThread did not reach pinned immediate SetFrameBuf");
      auto result = pruntime::service_display_import(
          {immediate_set_library->name, boundary.function_nid()}, main, *memory,
          display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "post-resched sceDisplaySetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto get_framebuf = scheduler.run(
          main, media_engine, *memory, interpreter, 32U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* get_framebuf_library = boundary.library();
      const auto top_address_pointer = main.read_gpr(4U);
      const auto stride_pointer = main.read_gpr(5U);
      const auto pixel_format_pointer = main.read_gpr(6U);
      check(get_framebuf.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && get_framebuf_library != nullptr &&
                get_framebuf_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                top_address_pointer == 0x09fbfe9cU &&
                stride_pointer == 0x09fbfea0U &&
                pixel_format_pointer == 0x09fbfea4U && main.read_gpr(7U) == 0U,
            "post-resched SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {get_framebuf_library->name, boundary.function_nid()}, main, *memory,
          display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, top_address_pointer,
                                "could not read GetFrameBuf topaddr") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, stride_pointer,
                                "could not read GetFrameBuf stride") == 512U &&
                read_guest_word(*memory, main, pixel_format_pointer,
                                "could not read GetFrameBuf pixel format") == 3U,
            "post-resched sceDisplayGetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto vblank_time = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* vblank_time_library = boundary.library();
      const auto reached_vblank_time =
          vblank_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && vblank_time_library != nullptr &&
          vblank_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881ca34U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_vblank_time) {
        std::cerr << "post-resched vblank-time actual reason="
                  << static_cast<int>(vblank_time.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (vblank_time_library == nullptr ? "<none>"
                                                     : vblank_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_vblank_time,
            "post-resched GetFrameBuf did not reach pinned vblank-time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto second_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* second_terminate_library = boundary.library();
      check(second_terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && second_terminate_library != nullptr &&
                second_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U,
            "vblank-time import did not reach pinned second TerminateThread");
      resume_from_import(main, 0U);
      const auto second_start = scheduler.run(
          main, media_engine, *memory, interpreter, 3000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* second_start_library = boundary.library();
      check(second_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && second_start_library != nullptr &&
                second_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U,
            "second TerminateThread did not reach pinned resched StartThread");
      resume_from_import(main, 0U);
      const auto pending_set = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* pending_set_library = boundary.library();
      check(pending_set.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && pending_set_library != nullptr &&
                pending_set_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplaySetFrameBufNid &&
                main.read_gpr(31U) == 0x088042f0U &&
                main.read_gpr(4U) == pmem::kVramPhysicalBase &&
                main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
                main.read_gpr(7U) == 1U,
            "second resched StartThread did not reach pinned pending SetFrameBuf");
      result = pruntime::service_display_import(
          {pending_set_library->name, boundary.function_nid()}, main, *memory,
          display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "post-resched pending sceDisplaySetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto pending_get = scheduler.run(
          main, media_engine, *memory, interpreter, 32U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* pending_get_library = boundary.library();
      const auto pending_top_pointer = main.read_gpr(4U);
      const auto pending_stride_pointer = main.read_gpr(5U);
      const auto pending_format_pointer = main.read_gpr(6U);
      check(pending_get.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && pending_get_library != nullptr &&
                pending_get_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                pending_top_pointer == 0x09fbfe9cU &&
                pending_stride_pointer == 0x09fbfea0U &&
                pending_format_pointer == 0x09fbfea4U &&
                main.read_gpr(7U) == 1U,
            "pending SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {pending_get_library->name, boundary.function_nid()}, main, *memory,
          display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, pending_top_pointer,
                                "could not read pending GetFrameBuf topaddr") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, pending_stride_pointer,
                                "could not read pending GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, pending_format_pointer,
                    "could not read pending GetFrameBuf pixel format") == 3U,
            "post-resched pending sceDisplayGetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto second_vblank_time = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* second_vblank_time_library = boundary.library();
      check(second_vblank_time.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && second_vblank_time_library != nullptr &&
                second_vblank_time_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
                main.read_gpr(31U) == 0x08804de0U &&
                main.read_gpr(4U) == 0x0881c9a4U &&
                main.read_gpr(5U) == 0x0881ca40U &&
                main.read_gpr(6U) == 0U &&
                main.read_gpr(7U) == pmem::kVramPhysicalBase &&
                main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U,
            "pending GetFrameBuf did not reach pinned second vblank-time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto third_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* third_terminate_library = boundary.library();
      check(third_terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && third_terminate_library != nullptr &&
                third_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U,
            "second vblank-time import did not reach pinned third TerminateThread");
      resume_from_import(main, 0U);
      const auto third_start = scheduler.run(
          main, media_engine, *memory, interpreter, 3000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* third_start_library = boundary.library();
      check(third_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && third_start_library != nullptr &&
                third_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U,
            "third TerminateThread did not reach pinned resched StartThread");
      resume_from_import(main, 0U);
      const auto invalid_sync_set = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* invalid_sync_set_library = boundary.library();
      const auto reached_invalid_sync_set =
          invalid_sync_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && invalid_sync_set_library != nullptr &&
          invalid_sync_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0xffffffffU &&
          main.read_gpr(8U) == 0xffffffffU &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_invalid_sync_set) {
        std::cerr << "invalid-sync actual reason="
                  << static_cast<int>(invalid_sync_set.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (invalid_sync_set_library == nullptr
                          ? "<none>"
                          : invalid_sync_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_invalid_sync_set,
            "third resched StartThread did not reach pinned invalid-sync SetFrameBuf");
      result = pruntime::service_display_import(
          {invalid_sync_set_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::InvalidSync &&
                result.return_value == pruntime::kSceDisplayErrorInvalidSync &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync,
            "sync=-1 sceDisplaySetFrameBuf was not rejected as invalid sync");
      resume_from_import(main, main.read_gpr(2U));
      const auto invalid_sync_get = scheduler.run(
          main, media_engine, *memory, interpreter, 32U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* invalid_sync_get_library = boundary.library();
      const auto invalid_sync_top_pointer = main.read_gpr(4U);
      const auto invalid_sync_stride_pointer = main.read_gpr(5U);
      const auto invalid_sync_format_pointer = main.read_gpr(6U);
      check(invalid_sync_get.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && invalid_sync_get_library != nullptr &&
                invalid_sync_get_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                invalid_sync_top_pointer == 0x09fbfe9cU &&
                invalid_sync_stride_pointer == 0x09fbfea0U &&
                invalid_sync_format_pointer == 0x09fbfea4U &&
                main.read_gpr(7U) == 0xffffffffU &&
                main.read_gpr(8U) == 0xffffffffU &&
                main.read_gpr(9U) == 0x20U,
            "invalid-sync SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {invalid_sync_get_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::InvalidSync &&
                result.return_value == pruntime::kSceDisplayErrorInvalidSync &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync &&
                read_guest_word(*memory, main, invalid_sync_top_pointer,
                                "could not read invalid-sync GetFrameBuf topaddr") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, invalid_sync_stride_pointer,
                                "could not read invalid-sync GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, invalid_sync_format_pointer,
                    "could not read invalid-sync GetFrameBuf pixel format") == 3U,
            "sync=-1 sceDisplayGetFrameBuf was not rejected as invalid sync");
      resume_from_import(main, main.read_gpr(2U));
      const auto invalid_sync_time = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* invalid_sync_time_library = boundary.library();
      const auto reached_invalid_sync_time =
          invalid_sync_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && invalid_sync_time_library != nullptr &&
          invalid_sync_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881ca4cU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSync &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_invalid_sync_time) {
        std::cerr << "invalid-sync time actual reason="
                  << static_cast<int>(invalid_sync_time.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (invalid_sync_time_library == nullptr
                          ? "<none>"
                          : invalid_sync_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_invalid_sync_time,
            "invalid-sync GetFrameBuf did not reach pinned failure-report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto fourth_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* fourth_terminate_library = boundary.library();
      check(fourth_terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && fourth_terminate_library != nullptr &&
                fourth_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U,
            "failure-report time import did not reach pinned fourth TerminateThread");
      resume_from_import(main, 0U);
      const auto fourth_start = scheduler.run(
          main, media_engine, *memory, interpreter, 3000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* fourth_start_library = boundary.library();
      check(fourth_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && fourth_start_library != nullptr &&
                fourth_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U,
            "fourth TerminateThread did not reach pinned resched StartThread");
      resume_from_import(main, 0U);
      const auto second_invalid_sync_set = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* second_invalid_sync_set_library = boundary.library();
      check(second_invalid_sync_set.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                second_invalid_sync_set_library != nullptr &&
                second_invalid_sync_set_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplaySetFrameBufNid &&
                main.read_gpr(31U) == 0x088042f0U &&
                main.read_gpr(4U) == pmem::kVramPhysicalBase &&
                main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
                main.read_gpr(7U) == 0xffffffffU &&
                main.read_gpr(8U) == 0xffffffffU,
            "fourth resched StartThread did not reach second invalid-sync SetFrameBuf");
      result = pruntime::service_display_import(
          {second_invalid_sync_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::InvalidSync &&
                result.return_value == pruntime::kSceDisplayErrorInvalidSync &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync,
            "second sync=-1 sceDisplaySetFrameBuf was not rejected as invalid sync");
      resume_from_import(main, main.read_gpr(2U));
      const auto second_invalid_sync_get = scheduler.run(
          main, media_engine, *memory, interpreter, 32U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* second_invalid_sync_get_library = boundary.library();
      check(second_invalid_sync_get.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                second_invalid_sync_get_library != nullptr &&
                second_invalid_sync_get_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                main.read_gpr(4U) == 0x09fbfe9cU &&
                main.read_gpr(5U) == 0x09fbfea0U &&
                main.read_gpr(6U) == 0x09fbfea4U &&
                main.read_gpr(7U) == 0xffffffffU &&
                main.read_gpr(8U) == 0xffffffffU,
            "second invalid-sync SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {second_invalid_sync_get_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::InvalidSync &&
                result.return_value == pruntime::kSceDisplayErrorInvalidSync &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync,
            "second sync=-1 sceDisplayGetFrameBuf was not rejected as invalid sync");
      resume_from_import(main, main.read_gpr(2U));
      const auto second_invalid_sync_time = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* second_invalid_sync_time_library = boundary.library();
      check(second_invalid_sync_time.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                second_invalid_sync_time_library != nullptr &&
                second_invalid_sync_time_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
                main.read_gpr(31U) == 0x08804de0U &&
                main.read_gpr(4U) == 0x0881c974U &&
                main.read_gpr(5U) == 0x0881ca54U &&
                main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSync,
            "second invalid-sync GetFrameBuf did not reach pinned failure-report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto fifth_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* fifth_terminate_library = boundary.library();
      check(fifth_terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && fifth_terminate_library != nullptr &&
                fifth_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "second failure-report time import did not reach pinned fifth TerminateThread");
      resume_from_import(main, 0U);
      const auto fifth_start = scheduler.run(
          main, media_engine, *memory, interpreter, 3000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* fifth_start_library = boundary.library();
      check(fifth_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && fifth_start_library != nullptr &&
                fifth_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "fifth TerminateThread did not reach pinned resched StartThread");
      resume_from_import(main, 0U);
      const auto transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 3000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* transcript_write_library = boundary.library();
      check(transcript_write.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && transcript_write_library != nullptr &&
                transcript_write_library->name == "IoFileMgrForUser" &&
                boundary.function_nid() == kIoWriteNid &&
                main.read_gpr(31U) == 0x0880e364U &&
                main.read_gpr(4U) == 1U &&
                main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
                main.read_gpr(6U) == 0x10U &&
                main.read_gpr(7U) == kReschedThreadId &&
                main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
                main.read_gpr(9U) == 0x10U,
            "second invalid-sync report did not reach pinned sceIoWrite frontier");
      resume_from_import(main, main.read_gpr(6U));
      const std::array<std::uint32_t, 5U> transcript_tail_lengths{
          0x3fU, 0x3dU, 0x3cU, 0x3bU, 0x1U};
      for (const auto length : transcript_tail_lengths) {
        const auto write = scheduler.run(main, media_engine, *memory,
                                         interpreter, 1000U,
                                         pc::InstructionTiming{}, nullptr,
                                         &boundary);
        const auto* write_library = boundary.library();
        const auto reached_write =
            write.reason == pc::StopReason::InstructionBoundary &&
            !boundary.escaped() && write_library != nullptr &&
            write_library->name == "IoFileMgrForUser" &&
            boundary.function_nid() == kIoWriteNid &&
            main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
            main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
            main.read_gpr(6U) == length &&
            main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
            main.read_gpr(9U) == length;
        if (!reached_write) {
          std::cerr << "transcript write actual expected_len=0x" << std::hex
                    << length << " reason=" << static_cast<int>(write.reason)
                    << " escaped=" << boundary.escaped() << " lib="
                    << (write_library == nullptr ? "<none>"
                                                 : write_library->name)
                    << " nid=0x" << boundary.function_nid() << " ra=0x"
                    << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
                    << " a1=0x" << main.read_gpr(5U) << " a2=0x"
                    << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
                    << " t0=0x" << main.read_gpr(8U) << " t1=0x"
                    << main.read_gpr(9U) << std::dec << '\n';
        }
        check(reached_write,
              "transcript write burst did not stay on pinned sceIoWrite frontier");
        resume_from_import(main, length);
      }
      const auto transcript_time = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* transcript_time_library = boundary.library();
      check(transcript_time.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && transcript_time_library != nullptr &&
                transcript_time_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
                main.read_gpr(31U) == 0x08804de0U &&
                main.read_gpr(4U) == 0x0881ca58U &&
                main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
                main.read_gpr(6U) == kHarnessHeapBase + 0x51U &&
                main.read_gpr(7U) == kReschedThreadId &&
                main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
                main.read_gpr(9U) == 1U,
            "transcript write burst did not reach pinned time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto format_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* format_terminate_library = boundary.library();
      check(format_terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && format_terminate_library != nullptr &&
                format_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "transcript time import did not reach pinned Format-section TerminateThread");
      resume_from_import(main, 0U);
      const auto format_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* format_start_library = boundary.library();
      check(format_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && format_start_library != nullptr &&
                format_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "Format-section TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto format_set = scheduler.run(main, media_engine, *memory,
                                            interpreter, 1000U,
                                            pc::InstructionTiming{}, nullptr,
                                            &boundary);
      const auto* format_set_library = boundary.library();
      check(format_set.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && format_set_library != nullptr &&
                format_set_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplaySetFrameBufNid &&
                main.read_gpr(31U) == 0x088042f0U &&
                main.read_gpr(4U) == pmem::kVramPhysicalBase &&
                main.read_gpr(5U) == 512U && main.read_gpr(6U) == 0U &&
                main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
                main.read_gpr(9U) == 0x20U,
            "transcript write burst did not reach first Format-section SetFrameBuf");
      result = pruntime::service_display_import(
          {format_set_library->name, boundary.function_nid()}, main, *memory,
          display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value == pruntime::kSceDisplayErrorInvalidSync &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync,
            "Format-section immediate 565 SetFrameBuf was not rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto format_get = scheduler.run(main, media_engine, *memory,
                                            interpreter, 32U,
                                            pc::InstructionTiming{}, nullptr,
                                            &boundary);
      const auto* format_get_library = boundary.library();
      const auto format_top_pointer = main.read_gpr(4U);
      const auto format_stride_pointer = main.read_gpr(5U);
      const auto format_pixel_format_pointer = main.read_gpr(6U);
      check(format_get.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && format_get_library != nullptr &&
                format_get_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                format_top_pointer == 0x09fbfe9cU &&
                format_stride_pointer == 0x09fbfea0U &&
                format_pixel_format_pointer == 0x09fbfea4U &&
                main.read_gpr(7U) == 0U,
            "Format-section immediate 565 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {format_get_library->name, boundary.function_nid()}, main, *memory,
          display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, format_top_pointer,
                                "could not read format GetFrameBuf topaddr") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, format_stride_pointer,
                                "could not read format GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, format_pixel_format_pointer,
                    "could not read format GetFrameBuf pixel format") == 3U,
            "Format-section GetFrameBuf did not preserve immediate state");
      resume_from_import(main, main.read_gpr(2U));
      const auto format_time = scheduler.run(main, media_engine, *memory,
                                             interpreter, 1000U,
                                             pc::InstructionTiming{}, nullptr,
                                             &boundary);
      const auto* format_time_library = boundary.library();
      const auto reached_format_time =
          format_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && format_time_library != nullptr &&
          format_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881ca60U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSync &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_format_time) {
        std::cerr << "format time actual reason="
                  << static_cast<int>(format_time.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (format_time_library == nullptr ? "<none>"
                                                     : format_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_format_time,
            "Format-section GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto latched_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* latched_terminate_library = boundary.library();
      check(latched_terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && latched_terminate_library != nullptr &&
                latched_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "Format-section report time did not reach pinned Latched-565 TerminateThread");
      resume_from_import(main, 0U);
      const auto latched_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* latched_start_library = boundary.library();
      check(latched_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && latched_start_library != nullptr &&
                latched_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "Latched-565 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto latched_set = scheduler.run(main, media_engine, *memory,
                                             interpreter, 1000U,
                                             pc::InstructionTiming{}, nullptr,
                                             &boundary);
      const auto* latched_set_library = boundary.library();
      const auto reached_latched_set =
          latched_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && latched_set_library != nullptr &&
          latched_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_latched_set) {
        std::cerr << "latched 565 set actual reason="
                  << static_cast<int>(latched_set.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (latched_set_library == nullptr ? "<none>"
                                                     : latched_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_latched_set,
            "Format-section report did not reach pinned Latched-565 SetFrameBuf");
      result = pruntime::service_display_import(
          {latched_set_library->name, boundary.function_nid()}, main, *memory,
          display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "Latched-565 sceDisplaySetFrameBuf was not accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto latched_get = scheduler.run(main, media_engine, *memory,
                                             interpreter, 32U,
                                             pc::InstructionTiming{}, nullptr,
                                             &boundary);
      const auto* latched_get_library = boundary.library();
      const auto latched_top_pointer = main.read_gpr(4U);
      const auto latched_stride_pointer = main.read_gpr(5U);
      const auto latched_pixel_format_pointer = main.read_gpr(6U);
      check(latched_get.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && latched_get_library != nullptr &&
                latched_get_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                latched_top_pointer == 0x09fbfe9cU &&
                latched_stride_pointer == 0x09fbfea0U &&
                latched_pixel_format_pointer == 0x09fbfea4U &&
                main.read_gpr(7U) == 1U,
            "Latched-565 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {latched_get_library->name, boundary.function_nid()}, main, *memory,
          display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, latched_top_pointer,
                                "could not read latched 565 GetFrameBuf topaddr") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, latched_stride_pointer,
                                "could not read latched 565 GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, latched_pixel_format_pointer,
                    "could not read latched 565 GetFrameBuf pixel format") == 0U,
            "Latched-565 sceDisplayGetFrameBuf did not report pending format 0");
      resume_from_import(main, main.read_gpr(2U));
      const auto latched_time = scheduler.run(main, media_engine, *memory,
                                              interpreter, 1000U,
                                              pc::InstructionTiming{}, nullptr,
                                              &boundary);
      const auto* latched_time_library = boundary.library();
      const auto reached_latched_time =
          latched_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && latched_time_library != nullptr &&
          latched_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881ca74U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 0U;
      if (!reached_latched_time) {
        std::cerr << "latched 565 time actual reason="
                  << static_cast<int>(latched_time.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (latched_time_library == nullptr ? "<none>"
                                                      : latched_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_latched_time,
            "Latched-565 GetFrameBuf did not reach pinned report time import");
      check(display.present_frame_boundary(*memory) ==
                pdisplay::DisplayControllerStatus::Ok,
            "Latched-565 pending framebuffer did not present at frame boundary");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto post_latch_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* post_latch_terminate_library = boundary.library();
      check(post_latch_terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                post_latch_terminate_library != nullptr &&
                post_latch_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "Latched-565 report time did not reach pinned post-latch TerminateThread");
      resume_from_import(main, 0U);
      const auto post_latch_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* post_latch_start_library = boundary.library();
      check(post_latch_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && post_latch_start_library != nullptr &&
                post_latch_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "post-latch TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto post_latch_set = scheduler.run(main, media_engine, *memory,
                                                interpreter, 1000U,
                                                pc::InstructionTiming{},
                                                nullptr, &boundary);
      const auto* post_latch_set_library = boundary.library();
      const auto reached_post_latch_set =
          post_latch_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && post_latch_set_library != nullptr &&
          post_latch_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_post_latch_set) {
        std::cerr << "post-latch 565 set actual reason="
                  << static_cast<int>(post_latch_set.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (post_latch_set_library == nullptr
                          ? "<none>"
                          : post_latch_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_post_latch_set,
            "post-latch frame boundary did not reach pinned immediate 565 SetFrameBuf");
      result = pruntime::service_display_import(
          {post_latch_set_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "post-latch immediate 565 sceDisplaySetFrameBuf was not accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto post_latch_get = scheduler.run(main, media_engine, *memory,
                                                interpreter, 32U,
                                                pc::InstructionTiming{},
                                                nullptr, &boundary);
      const auto* post_latch_get_library = boundary.library();
      const auto post_latch_top_pointer = main.read_gpr(4U);
      const auto post_latch_stride_pointer = main.read_gpr(5U);
      const auto post_latch_pixel_format_pointer = main.read_gpr(6U);
      check(post_latch_get.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && post_latch_get_library != nullptr &&
                post_latch_get_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                post_latch_top_pointer == 0x09fbfe9cU &&
                post_latch_stride_pointer == 0x09fbfea0U &&
                post_latch_pixel_format_pointer == 0x09fbfea4U &&
                main.read_gpr(7U) == 0U,
            "post-latch immediate 565 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {post_latch_get_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, post_latch_top_pointer,
                                "could not read post-latch 565 GetFrameBuf topaddr") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, post_latch_stride_pointer,
                                "could not read post-latch 565 GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, post_latch_pixel_format_pointer,
                    "could not read post-latch 565 GetFrameBuf pixel format") == 0U,
            "post-latch immediate 565 GetFrameBuf did not report format 0");
      resume_from_import(main, main.read_gpr(2U));
      const auto post_latch_time = scheduler.run(main, media_engine, *memory,
                                                 interpreter, 1000U,
                                                 pc::InstructionTiming{},
                                                 nullptr, &boundary);
      const auto* post_latch_time_library = boundary.library();
      const auto reached_post_latch_time =
          post_latch_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && post_latch_time_library != nullptr &&
          post_latch_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881ca88U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 0U;
      if (!reached_post_latch_time) {
        std::cerr << "post-latch 565 time actual reason="
                  << static_cast<int>(post_latch_time.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (post_latch_time_library == nullptr
                          ? "<none>"
                          : post_latch_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_post_latch_time,
            "post-latch immediate 565 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto next_format_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* next_format_terminate_library = boundary.library();
      check(next_format_terminate.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                next_format_terminate_library != nullptr &&
                next_format_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "post-latch 565 report time did not reach pinned next-format TerminateThread");
      resume_from_import(main, 0U);
      const auto next_format_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* next_format_start_library = boundary.library();
      check(next_format_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && next_format_start_library != nullptr &&
                next_format_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "next-format TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto next_format_set = scheduler.run(main, media_engine, *memory,
                                                 interpreter, 1000U,
                                                 pc::InstructionTiming{},
                                                 nullptr, &boundary);
      const auto* next_format_set_library = boundary.library();
      const auto reached_next_format_set =
          next_format_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && next_format_set_library != nullptr &&
          next_format_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 4U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_next_format_set) {
        std::cerr << "next-format set actual reason="
                  << static_cast<int>(next_format_set.reason) << " escaped="
                  << boundary.escaped() << " lib="
                  << (next_format_set_library == nullptr
                          ? "<none>"
                          : next_format_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_next_format_set,
            "post-latch 565 report did not reach pinned invalid-format SetFrameBuf");
      result = pruntime::service_display_import(
          {next_format_set_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value == pruntime::kSceDisplayErrorInvalidSync &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync,
            "pending invalid-format sceDisplaySetFrameBuf was not rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto next_format_get = scheduler.run(main, media_engine, *memory,
                                                 interpreter, 32U,
                                                 pc::InstructionTiming{},
                                                 nullptr, &boundary);
      const auto* next_format_get_library = boundary.library();
      const auto next_format_top_pointer = main.read_gpr(4U);
      const auto next_format_stride_pointer = main.read_gpr(5U);
      const auto next_format_pixel_format_pointer = main.read_gpr(6U);
      check(next_format_get.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && next_format_get_library != nullptr &&
                next_format_get_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                next_format_top_pointer == 0x09fbfe9cU &&
                next_format_stride_pointer == 0x09fbfea0U &&
                next_format_pixel_format_pointer == 0x09fbfea4U &&
                main.read_gpr(7U) == 1U,
            "invalid-format SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {next_format_get_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, next_format_top_pointer,
                                "could not read invalid-format GetFrameBuf topaddr") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, next_format_stride_pointer,
                                "could not read invalid-format GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, next_format_pixel_format_pointer,
                    "could not read invalid-format GetFrameBuf pixel format") == 0U,
            "invalid-format GetFrameBuf did not preserve format 0");
      resume_from_import(main, main.read_gpr(2U));
      const auto invalid_format_time = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* invalid_format_time_library = boundary.library();
      const auto reached_invalid_format_time =
          invalid_format_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && invalid_format_time_library != nullptr &&
          invalid_format_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881caa8U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSync &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 0U;
      if (!reached_invalid_format_time) {
        std::cerr << "invalid-format time actual reason="
                  << static_cast<int>(invalid_format_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (invalid_format_time_library == nullptr
                          ? "<none>"
                          : invalid_format_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_invalid_format_time,
            "pending invalid-format GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_invalid_format_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_invalid_format_terminate_library = boundary.library();
      check(after_invalid_format_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_invalid_format_terminate_library != nullptr &&
                after_invalid_format_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "invalid-format report time did not reach pinned next TerminateThread");
      resume_from_import(main, 0U);
      const auto after_invalid_format_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_invalid_format_start_library = boundary.library();
      check(after_invalid_format_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_invalid_format_start_library != nullptr &&
                after_invalid_format_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "next TerminateThread did not reach pinned StartThread after invalid format");
      resume_from_import(main, 0U);
      const auto after_invalid_format_set = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_invalid_format_set_library = boundary.library();
      const auto reached_after_invalid_format_set =
          after_invalid_format_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_invalid_format_set_library != nullptr &&
          after_invalid_format_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U &&
          main.read_gpr(6U) == 0xffffffffU &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_invalid_format_set) {
        std::cerr << "after invalid-format set actual reason="
                  << static_cast<int>(after_invalid_format_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_invalid_format_set_library == nullptr
                          ? "<none>"
                          : after_invalid_format_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_invalid_format_set,
            "invalid-format report did not reach pinned pending format=-1 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_invalid_format_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value == pruntime::kSceDisplayErrorInvalidSync &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync,
            "pending format=-1 sceDisplaySetFrameBuf was not rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto minus_one_format_get = scheduler.run(
          main, media_engine, *memory, interpreter, 32U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* minus_one_format_get_library = boundary.library();
      const auto minus_one_format_top_pointer = main.read_gpr(4U);
      const auto minus_one_format_stride_pointer = main.read_gpr(5U);
      const auto minus_one_format_pixel_format_pointer = main.read_gpr(6U);
      check(minus_one_format_get.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && minus_one_format_get_library != nullptr &&
                minus_one_format_get_library->name == "sceDisplay" &&
                boundary.function_nid() == kDisplayGetFrameBufNid &&
                main.read_gpr(31U) == 0x08804314U &&
                minus_one_format_top_pointer == 0x09fbfe9cU &&
                minus_one_format_stride_pointer == 0x09fbfea0U &&
                minus_one_format_pixel_format_pointer == 0x09fbfea4U &&
                main.read_gpr(7U) == 1U,
            "pending format=-1 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {minus_one_format_get_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, minus_one_format_top_pointer,
                                "could not read format=-1 GetFrameBuf topaddr") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, minus_one_format_stride_pointer,
                                "could not read format=-1 GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, minus_one_format_pixel_format_pointer,
                    "could not read format=-1 GetFrameBuf pixel format") == 0U,
            "pending format=-1 GetFrameBuf did not preserve format 0");
      resume_from_import(main, main.read_gpr(2U));
      const auto minus_one_format_time = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* minus_one_format_time_library = boundary.library();
      const auto reached_minus_one_format_time =
          minus_one_format_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && minus_one_format_time_library != nullptr &&
          minus_one_format_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881cac0U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSync &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 0U;
      if (!reached_minus_one_format_time) {
        std::cerr << "format=-1 time actual reason="
                  << static_cast<int>(minus_one_format_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (minus_one_format_time_library == nullptr
                          ? "<none>"
                          : minus_one_format_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_minus_one_format_time,
            "pending format=-1 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_minus_one_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_terminate_library = boundary.library();
      check(after_minus_one_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_minus_one_terminate_library != nullptr &&
                after_minus_one_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "format=-1 report time did not reach pinned next TerminateThread");
      resume_from_import(main, 0U);
      const auto after_minus_one_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_start_library = boundary.library();
      check(after_minus_one_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_minus_one_start_library != nullptr &&
                after_minus_one_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "next TerminateThread did not reach pinned StartThread after format=-1");
      resume_from_import(main, 0U);
      const auto after_minus_one_set = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_set_library = boundary.library();
      const auto reached_after_minus_one_set =
          after_minus_one_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_minus_one_set_library != nullptr &&
          after_minus_one_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x0880460cU &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_minus_one_set) {
        std::cerr << "after format=-1 set actual reason="
                  << static_cast<int>(after_minus_one_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_minus_one_set_library == nullptr
                          ? "<none>"
                          : after_minus_one_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_minus_one_set,
            "format=-1 report did not reach pinned pending ABGR8888 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_minus_one_set_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "pending ABGR8888 sceDisplaySetFrameBuf was not accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_minus_one_immediate_set = scheduler.run(
          main, media_engine, *memory, interpreter, 64U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_immediate_set_library = boundary.library();
      const auto reached_after_minus_one_immediate_set =
          after_minus_one_immediate_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_minus_one_immediate_set_library != nullptr &&
          after_minus_one_immediate_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x0880462cU &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_minus_one_immediate_set) {
        std::cerr << "after format=-1 immediate set actual reason="
                  << static_cast<int>(after_minus_one_immediate_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_minus_one_immediate_set_library == nullptr
                          ? "<none>"
                          : after_minus_one_immediate_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_minus_one_immediate_set,
            "pending ABGR8888 SetFrameBuf did not reach pinned immediate ABGR8888 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_minus_one_immediate_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                result.return_value == pruntime::kSceDisplayOk &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "immediate ABGR8888 sceDisplaySetFrameBuf was not accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto restore_abgr_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* restore_abgr_write_library = boundary.library();
      const auto reached_restore_abgr_write =
          restore_abgr_write.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && restore_abgr_write_library != nullptr &&
          restore_abgr_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x0cU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x0cU;
      if (!reached_restore_abgr_write) {
        std::cerr << "restore ABGR8888 write actual reason="
                  << static_cast<int>(restore_abgr_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (restore_abgr_write_library == nullptr
                          ? "<none>"
                          : restore_abgr_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_restore_abgr_write,
            "immediate ABGR8888 restore did not reach pinned transcript write");
      resume_from_import(main, 0x0cU);
      const auto after_restore_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_write_library = boundary.library();
      const auto reached_after_restore_write =
          after_restore_write.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_restore_write_library != nullptr &&
          after_restore_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x4aU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x4aU;
      if (!reached_after_restore_write) {
        std::cerr << "after restore write actual reason="
                  << static_cast<int>(after_restore_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_restore_write_library == nullptr
                          ? "<none>"
                          : after_restore_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_restore_write,
            "post-restore transcript write did not reach pinned next write");
      resume_from_import(main, 0x4aU);
      const auto after_restore_second_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_second_write_library = boundary.library();
      const auto reached_after_restore_second_write =
          after_restore_second_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_restore_second_write_library != nullptr &&
          after_restore_second_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x44U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x44U;
      if (!reached_after_restore_second_write) {
        std::cerr << "after restore second write actual reason="
                  << static_cast<int>(after_restore_second_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_restore_second_write_library == nullptr
                          ? "<none>"
                          : after_restore_second_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_restore_second_write,
            "second post-restore transcript write did not reach pinned next frontier");
      resume_from_import(main, 0x44U);
      const auto after_restore_third_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_third_write_library = boundary.library();
      const auto reached_after_restore_third_write =
          after_restore_third_write.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_restore_third_write_library != nullptr &&
          after_restore_third_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x52U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x52U;
      if (!reached_after_restore_third_write) {
        std::cerr << "after restore third write actual reason="
                  << static_cast<int>(after_restore_third_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_restore_third_write_library == nullptr
                          ? "<none>"
                          : after_restore_third_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_restore_third_write,
            "third post-restore transcript write did not reach pinned next frontier");
      resume_from_import(main, 0x52U);
      const auto after_restore_fourth_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_fourth_write_library = boundary.library();
      const auto reached_after_restore_fourth_write =
          after_restore_fourth_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_restore_fourth_write_library != nullptr &&
          after_restore_fourth_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x4eU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x4eU;
      if (!reached_after_restore_fourth_write) {
        std::cerr << "after restore fourth write actual reason="
                  << static_cast<int>(after_restore_fourth_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_restore_fourth_write_library == nullptr
                          ? "<none>"
                          : after_restore_fourth_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_restore_fourth_write,
            "fourth post-restore transcript write did not reach pinned next frontier");
      resume_from_import(main, 0x4eU);
      const auto after_restore_fifth_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_fifth_write_library = boundary.library();
      const auto reached_after_restore_fifth_write =
          after_restore_fifth_write.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_restore_fifth_write_library != nullptr &&
          after_restore_fifth_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x4fU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x4fU;
      if (!reached_after_restore_fifth_write) {
        std::cerr << "after restore fifth write actual reason="
                  << static_cast<int>(after_restore_fifth_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_restore_fifth_write_library == nullptr
                          ? "<none>"
                          : after_restore_fifth_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_restore_fifth_write,
            "fifth post-restore transcript write did not reach pinned next frontier");
      resume_from_import(main, 0x4fU);
      const auto after_restore_sixth_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_sixth_write_library = boundary.library();
      const auto reached_after_restore_sixth_write =
          after_restore_sixth_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_restore_sixth_write_library != nullptr &&
          after_restore_sixth_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x1U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x1U;
      if (!reached_after_restore_sixth_write) {
        std::cerr << "after restore sixth write actual reason="
                  << static_cast<int>(after_restore_sixth_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_restore_sixth_write_library == nullptr
                          ? "<none>"
                          : after_restore_sixth_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_restore_sixth_write,
            "sixth post-restore transcript write did not reach pinned next frontier");
      resume_from_import(main, 0x1U);
      const auto after_restore_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_time_library = boundary.library();
      const auto reached_after_restore_time =
          after_restore_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_restore_time_library != nullptr &&
          after_restore_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881cad8U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == kHarnessHeapBase + 0x51U &&
          main.read_gpr(7U) == 3U && main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 1U;
      if (!reached_after_restore_time) {
        std::cerr << "after restore time actual reason="
                  << static_cast<int>(after_restore_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_restore_time_library == nullptr
                          ? "<none>"
                          : after_restore_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_restore_time,
            "post-restore transcript did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_restore_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_terminate_library = boundary.library();
      check(after_restore_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_restore_terminate_library != nullptr &&
                after_restore_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "post-restore report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_restore_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_start_library = boundary.library();
      check(after_restore_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && after_restore_start_library != nullptr &&
                after_restore_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "post-restore TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_restore_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_restore_set_library = boundary.library();
      const auto reached_after_restore_set =
          after_restore_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_restore_set_library != nullptr &&
          after_restore_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 256U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_restore_set) {
        std::cerr << "after restore set actual reason="
                  << static_cast<int>(after_restore_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_restore_set_library == nullptr
                          ? "<none>"
                          : after_restore_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_restore_set,
            "post-restore resched StartThread did not reach pinned SetFrameBuf");
      result = pruntime::service_display_import(
          {after_restore_set_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "post-restore narrow immediate SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_post_restore_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_restore_set_library = boundary.library();
      const auto reached_after_post_restore_set =
          after_post_restore_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_restore_set_library != nullptr &&
          after_post_restore_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_restore_set) {
        std::cerr << "after post-restore set actual reason="
                  << static_cast<int>(after_post_restore_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_restore_set_library == nullptr
                          ? "<none>"
                          : after_post_restore_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_restore_set,
            "post-restore narrow SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_post_restore_set_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read post-restore top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read post-restore stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read post-restore pixel format") == 3U,
            "post-restore GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_post_restore_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_restore_get_library = boundary.library();
      const auto reached_after_post_restore_get =
          after_post_restore_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_restore_get_library != nullptr &&
          after_post_restore_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881cae0U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_post_restore_get) {
        std::cerr << "after post-restore get actual reason="
                  << static_cast<int>(after_post_restore_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_restore_get_library == nullptr
                          ? "<none>"
                          : after_post_restore_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_restore_get,
            "post-restore GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_narrow_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_narrow_terminate_library = boundary.library();
      check(after_narrow_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_narrow_terminate_library != nullptr &&
                after_narrow_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "narrow SetFrameBuf report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_narrow_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_narrow_start_library = boundary.library();
      check(after_narrow_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() && after_narrow_start_library != nullptr &&
                after_narrow_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "narrow SetFrameBuf TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_narrow_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_narrow_report_library = boundary.library();
      const auto reached_after_narrow_report =
          after_narrow_report.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_narrow_report_library != nullptr &&
          after_narrow_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 256U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_narrow_report) {
        std::cerr << "after narrow report actual reason="
                  << static_cast<int>(after_narrow_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_narrow_report_library == nullptr
                          ? "<none>"
                          : after_narrow_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_narrow_report,
            "narrow SetFrameBuf report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_narrow_report_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "pending narrow SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_narrow_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_narrow_set_library = boundary.library();
      const auto reached_after_pending_narrow_set =
          after_pending_narrow_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_pending_narrow_set_library != nullptr &&
          after_pending_narrow_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_narrow_set) {
        std::cerr << "after pending narrow set actual reason="
                  << static_cast<int>(after_pending_narrow_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_narrow_set_library == nullptr
                          ? "<none>"
                          : after_pending_narrow_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_narrow_set,
            "pending narrow SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_pending_narrow_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read pending narrow top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read pending narrow stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read pending narrow pixel format") == 3U,
            "pending narrow GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_narrow_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_narrow_get_library = boundary.library();
      const auto reached_after_pending_narrow_get =
          after_pending_narrow_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_pending_narrow_get_library != nullptr &&
          after_pending_narrow_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881caf4U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_pending_narrow_get) {
        std::cerr << "after pending narrow get actual reason="
                  << static_cast<int>(after_pending_narrow_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_narrow_get_library == nullptr
                          ? "<none>"
                          : after_pending_narrow_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_narrow_get,
            "pending narrow GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_pending_narrow_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_narrow_terminate_library = boundary.library();
      check(after_pending_narrow_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_pending_narrow_terminate_library != nullptr &&
                after_pending_narrow_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "pending narrow report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_pending_narrow_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_narrow_start_library = boundary.library();
      check(after_pending_narrow_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_pending_narrow_start_library != nullptr &&
                after_pending_narrow_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "pending narrow TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_pending_narrow_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_narrow_report_library = boundary.library();
      const auto reached_after_pending_narrow_report =
          after_pending_narrow_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_narrow_report_library != nullptr &&
          after_pending_narrow_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 256U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_narrow_report) {
        std::cerr << "after pending narrow report actual reason="
                  << static_cast<int>(after_pending_narrow_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_narrow_report_library == nullptr
                          ? "<none>"
                          : after_pending_narrow_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_narrow_report,
            "pending narrow report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_pending_narrow_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "repeated narrow SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_repeated_narrow_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_narrow_set_library = boundary.library();
      const auto reached_after_repeated_narrow_set =
          after_repeated_narrow_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_repeated_narrow_set_library != nullptr &&
          after_repeated_narrow_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_repeated_narrow_set) {
        std::cerr << "after repeated narrow set actual reason="
                  << static_cast<int>(after_repeated_narrow_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_repeated_narrow_set_library == nullptr
                          ? "<none>"
                          : after_repeated_narrow_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_repeated_narrow_set,
            "repeated narrow SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_repeated_narrow_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read repeated narrow top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read repeated narrow stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read repeated narrow pixel format") == 3U,
            "repeated narrow GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_repeated_narrow_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_narrow_get_library = boundary.library();
      const auto reached_after_repeated_narrow_get =
          after_repeated_narrow_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_repeated_narrow_get_library != nullptr &&
          after_repeated_narrow_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881cb08U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_repeated_narrow_get) {
        std::cerr << "after repeated narrow get actual reason="
                  << static_cast<int>(after_repeated_narrow_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_repeated_narrow_get_library == nullptr
                          ? "<none>"
                          : after_repeated_narrow_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_repeated_narrow_get,
            "repeated narrow GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_repeated_narrow_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_narrow_terminate_library = boundary.library();
      check(after_repeated_narrow_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_repeated_narrow_terminate_library != nullptr &&
                after_repeated_narrow_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "repeated narrow report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_repeated_narrow_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_narrow_start_library = boundary.library();
      check(after_repeated_narrow_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_repeated_narrow_start_library != nullptr &&
                after_repeated_narrow_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "repeated narrow TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_repeated_narrow_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_narrow_report_library = boundary.library();
      const auto reached_after_repeated_narrow_report =
          after_repeated_narrow_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_repeated_narrow_report_library != nullptr &&
          after_repeated_narrow_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0xffffffc0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_repeated_narrow_report) {
        std::cerr << "after repeated narrow report actual reason="
                  << static_cast<int>(after_repeated_narrow_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_repeated_narrow_report_library == nullptr
                          ? "<none>"
                          : after_repeated_narrow_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_repeated_narrow_report,
            "repeated narrow report did not reach pinned negative-stride SetFrameBuf");
      result = pruntime::service_display_import(
          {after_repeated_narrow_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidAddress,
            "negative-stride RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_negative_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_negative_stride_set_library = boundary.library();
      const auto reached_after_negative_stride_set =
          after_negative_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_negative_stride_set_library != nullptr &&
          after_negative_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_negative_stride_set) {
        std::cerr << "after negative-stride set actual reason="
                  << static_cast<int>(after_negative_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_negative_stride_set_library == nullptr
                          ? "<none>"
                          : after_negative_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_negative_stride_set,
            "negative-stride SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_negative_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read negative-stride top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read negative-stride stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read negative-stride pixel format") == 3U,
            "negative-stride GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_negative_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_negative_stride_get_library = boundary.library();
      const auto reached_after_negative_stride_get =
          after_negative_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_negative_stride_get_library != nullptr &&
          after_negative_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidAddress &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_negative_stride_get) {
        std::cerr << "after negative-stride get actual reason="
                  << static_cast<int>(after_negative_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_negative_stride_get_library == nullptr
                          ? "<none>"
                          : after_negative_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_negative_stride_get,
            "negative-stride GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_negative_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_negative_stride_terminate_library = boundary.library();
      check(after_negative_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_negative_stride_terminate_library != nullptr &&
                after_negative_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "negative-stride report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_negative_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_negative_stride_start_library = boundary.library();
      check(after_negative_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_negative_stride_start_library != nullptr &&
                after_negative_stride_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "negative-stride TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_negative_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_negative_stride_report_library = boundary.library();
      const auto reached_after_negative_stride_report =
          after_negative_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_negative_stride_report_library != nullptr &&
          after_negative_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0xffffffffU && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_negative_stride_report) {
        std::cerr << "after negative-stride report actual reason="
                  << static_cast<int>(after_negative_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_negative_stride_report_library == nullptr
                          ? "<none>"
                          : after_negative_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_negative_stride_report,
            "negative-stride report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_negative_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidAddress,
            "stride=-1 RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_minus_one_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_stride_set_library = boundary.library();
      const auto reached_after_minus_one_stride_set =
          after_minus_one_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_minus_one_stride_set_library != nullptr &&
          after_minus_one_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_minus_one_stride_set) {
        std::cerr << "after stride=-1 set actual reason="
                  << static_cast<int>(after_minus_one_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_minus_one_stride_set_library == nullptr
                          ? "<none>"
                          : after_minus_one_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_minus_one_stride_set,
            "stride=-1 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_minus_one_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=-1 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=-1 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=-1 pixel format") == 3U,
            "stride=-1 GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_minus_one_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_stride_get_library = boundary.library();
      const auto reached_after_minus_one_stride_get =
          after_minus_one_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_minus_one_stride_get_library != nullptr &&
          after_minus_one_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidAddress &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_minus_one_stride_get) {
        std::cerr << "after stride=-1 get actual reason="
                  << static_cast<int>(after_minus_one_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_minus_one_stride_get_library == nullptr
                          ? "<none>"
                          : after_minus_one_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_minus_one_stride_get,
            "stride=-1 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_minus_one_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_stride_terminate_library = boundary.library();
      check(after_minus_one_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_minus_one_stride_terminate_library != nullptr &&
                after_minus_one_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=-1 report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_minus_one_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_stride_start_library = boundary.library();
      check(after_minus_one_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_minus_one_stride_start_library != nullptr &&
                after_minus_one_stride_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=-1 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_minus_one_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_minus_one_stride_report_library = boundary.library();
      const auto reached_after_minus_one_stride_report =
          after_minus_one_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_minus_one_stride_report_library != nullptr &&
          after_minus_one_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_minus_one_stride_report) {
        std::cerr << "after stride=-1 report actual reason="
                  << static_cast<int>(after_minus_one_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_minus_one_stride_report_library == nullptr
                          ? "<none>"
                          : after_minus_one_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_minus_one_stride_report,
            "stride=-1 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_minus_one_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "zero-stride RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_zero_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_set_library = boundary.library();
      const auto reached_after_zero_stride_set =
          after_zero_stride_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_zero_stride_set_library != nullptr &&
          after_zero_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_zero_stride_set) {
        std::cerr << "after zero-stride set actual reason="
                  << static_cast<int>(after_zero_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_zero_stride_set_library == nullptr
                          ? "<none>"
                          : after_zero_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_zero_stride_set,
            "zero-stride SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_zero_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read zero-stride top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read zero-stride stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read zero-stride pixel format") == 3U,
            "zero-stride GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_zero_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_get_library = boundary.library();
      const auto reached_after_zero_stride_get =
          after_zero_stride_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_zero_stride_get_library != nullptr &&
          after_zero_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_zero_stride_get) {
        std::cerr << "after zero-stride get actual reason="
                  << static_cast<int>(after_zero_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_zero_stride_get_library == nullptr
                          ? "<none>"
                          : after_zero_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_zero_stride_get,
            "zero-stride GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_zero_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_terminate_library = boundary.library();
      check(after_zero_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_zero_stride_terminate_library != nullptr &&
                after_zero_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "zero-stride report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_zero_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_start_library = boundary.library();
      check(after_zero_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_zero_stride_start_library != nullptr &&
                after_zero_stride_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "zero-stride TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_zero_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_report_library = boundary.library();
      const auto reached_after_zero_stride_report =
          after_zero_stride_report.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_zero_stride_report_library != nullptr &&
          after_zero_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 1U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_zero_stride_report) {
        std::cerr << "after zero-stride report actual reason="
                  << static_cast<int>(after_zero_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_zero_stride_report_library == nullptr
                          ? "<none>"
                          : after_zero_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_zero_stride_report,
            "zero-stride report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_zero_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "stride=1 RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_one_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_stride_set_library = boundary.library();
      const auto reached_after_one_stride_set =
          after_one_stride_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_one_stride_set_library != nullptr &&
          after_one_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_one_stride_set) {
        std::cerr << "after stride=1 set actual reason="
                  << static_cast<int>(after_one_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_one_stride_set_library == nullptr
                          ? "<none>"
                          : after_one_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_one_stride_set,
            "stride=1 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_one_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=1 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=1 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=1 pixel format") == 3U,
            "stride=1 GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_one_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_stride_get_library = boundary.library();
      const auto reached_after_one_stride_get =
          after_one_stride_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_one_stride_get_library != nullptr &&
          after_one_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_one_stride_get) {
        std::cerr << "after stride=1 get actual reason="
                  << static_cast<int>(after_one_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_one_stride_get_library == nullptr
                          ? "<none>"
                          : after_one_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_one_stride_get,
            "stride=1 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_one_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_stride_terminate_library = boundary.library();
      check(after_one_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_one_stride_terminate_library != nullptr &&
                after_one_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=1 report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_one_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_stride_start_library = boundary.library();
      check(after_one_stride_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_one_stride_start_library != nullptr &&
                after_one_stride_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=1 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_one_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_stride_report_library = boundary.library();
      const auto reached_after_one_stride_report =
          after_one_stride_report.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_one_stride_report_library != nullptr &&
          after_one_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x10U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_one_stride_report) {
        std::cerr << "after stride=1 report actual reason="
                  << static_cast<int>(after_one_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_one_stride_report_library == nullptr
                          ? "<none>"
                          : after_one_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_one_stride_report,
            "stride=1 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_one_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "stride=16 RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_sixteen_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixteen_stride_set_library = boundary.library();
      const auto reached_after_sixteen_stride_set =
          after_sixteen_stride_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_sixteen_stride_set_library != nullptr &&
          after_sixteen_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_sixteen_stride_set) {
        std::cerr << "after stride=16 set actual reason="
                  << static_cast<int>(after_sixteen_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_sixteen_stride_set_library == nullptr
                          ? "<none>"
                          : after_sixteen_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_sixteen_stride_set,
            "stride=16 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_sixteen_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=16 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=16 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=16 pixel format") == 3U,
            "stride=16 GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_sixteen_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixteen_stride_get_library = boundary.library();
      const auto reached_after_sixteen_stride_get =
          after_sixteen_stride_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_sixteen_stride_get_library != nullptr &&
          after_sixteen_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_sixteen_stride_get) {
        std::cerr << "after stride=16 get actual reason="
                  << static_cast<int>(after_sixteen_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_sixteen_stride_get_library == nullptr
                          ? "<none>"
                          : after_sixteen_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_sixteen_stride_get,
            "stride=16 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_sixteen_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixteen_stride_terminate_library = boundary.library();
      check(after_sixteen_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_sixteen_stride_terminate_library != nullptr &&
                after_sixteen_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=16 report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_sixteen_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixteen_stride_start_library = boundary.library();
      check(after_sixteen_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_sixteen_stride_start_library != nullptr &&
                after_sixteen_stride_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=16 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_sixteen_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixteen_stride_report_library = boundary.library();
      const auto reached_after_sixteen_stride_report =
          after_sixteen_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_sixteen_stride_report_library != nullptr &&
          after_sixteen_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x20U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_sixteen_stride_report) {
        std::cerr << "after stride=16 report actual reason="
                  << static_cast<int>(after_sixteen_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_sixteen_stride_report_library == nullptr
                          ? "<none>"
                          : after_sixteen_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_sixteen_stride_report,
            "stride=16 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_sixteen_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "stride=32 RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_thirty_two_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_stride_set_library = boundary.library();
      const auto reached_after_thirty_two_stride_set =
          after_thirty_two_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_thirty_two_stride_set_library != nullptr &&
          after_thirty_two_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_thirty_two_stride_set) {
        std::cerr << "after stride=32 set actual reason="
                  << static_cast<int>(after_thirty_two_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_thirty_two_stride_set_library == nullptr
                          ? "<none>"
                          : after_thirty_two_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_thirty_two_stride_set,
            "stride=32 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_thirty_two_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=32 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=32 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=32 pixel format") == 3U,
            "stride=32 GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_thirty_two_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_stride_get_library = boundary.library();
      const auto reached_after_thirty_two_stride_get =
          after_thirty_two_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_thirty_two_stride_get_library != nullptr &&
          after_thirty_two_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_thirty_two_stride_get) {
        std::cerr << "after stride=32 get actual reason="
                  << static_cast<int>(after_thirty_two_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_thirty_two_stride_get_library == nullptr
                          ? "<none>"
                          : after_thirty_two_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_thirty_two_stride_get,
            "stride=32 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_thirty_two_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_stride_terminate_library = boundary.library();
      check(after_thirty_two_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_thirty_two_stride_terminate_library != nullptr &&
                after_thirty_two_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=32 report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_thirty_two_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_stride_start_library = boundary.library();
      check(after_thirty_two_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_thirty_two_stride_start_library != nullptr &&
                after_thirty_two_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=32 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_thirty_two_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_stride_report_library = boundary.library();
      const auto reached_after_thirty_two_stride_report =
          after_thirty_two_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_thirty_two_stride_report_library != nullptr &&
          after_thirty_two_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x40U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_thirty_two_stride_report) {
        std::cerr << "after stride=32 report actual reason="
                  << static_cast<int>(after_thirty_two_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_thirty_two_stride_report_library == nullptr
                          ? "<none>"
                          : after_thirty_two_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_thirty_two_stride_report,
            "stride=32 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_thirty_two_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "stride=64 RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_sixty_four_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixty_four_stride_set_library = boundary.library();
      const auto reached_after_sixty_four_stride_set =
          after_sixty_four_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_sixty_four_stride_set_library != nullptr &&
          after_sixty_four_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_sixty_four_stride_set) {
        std::cerr << "after stride=64 set actual reason="
                  << static_cast<int>(after_sixty_four_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_sixty_four_stride_set_library == nullptr
                          ? "<none>"
                          : after_sixty_four_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_sixty_four_stride_set,
            "stride=64 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_sixty_four_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=64 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=64 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=64 pixel format") == 3U,
            "stride=64 GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_sixty_four_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixty_four_stride_get_library = boundary.library();
      const auto reached_after_sixty_four_stride_get =
          after_sixty_four_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_sixty_four_stride_get_library != nullptr &&
          after_sixty_four_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_sixty_four_stride_get) {
        std::cerr << "after stride=64 get actual reason="
                  << static_cast<int>(after_sixty_four_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_sixty_four_stride_get_library == nullptr
                          ? "<none>"
                          : after_sixty_four_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_sixty_four_stride_get,
            "stride=64 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_sixty_four_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixty_four_stride_terminate_library =
          boundary.library();
      check(after_sixty_four_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_sixty_four_stride_terminate_library != nullptr &&
                after_sixty_four_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=64 report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_sixty_four_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixty_four_stride_start_library = boundary.library();
      check(after_sixty_four_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_sixty_four_stride_start_library != nullptr &&
                after_sixty_four_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=64 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_sixty_four_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_sixty_four_stride_report_library = boundary.library();
      const auto reached_after_sixty_four_stride_report =
          after_sixty_four_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_sixty_four_stride_report_library != nullptr &&
          after_sixty_four_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x60U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_sixty_four_stride_report) {
        std::cerr << "after stride=64 report actual reason="
                  << static_cast<int>(after_sixty_four_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_sixty_four_stride_report_library == nullptr
                          ? "<none>"
                          : after_sixty_four_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_sixty_four_stride_report,
            "stride=64 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_sixty_four_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "stride=96 RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_ninety_six_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ninety_six_stride_set_library = boundary.library();
      const auto reached_after_ninety_six_stride_set =
          after_ninety_six_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_ninety_six_stride_set_library != nullptr &&
          after_ninety_six_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_ninety_six_stride_set) {
        std::cerr << "after stride=96 set actual reason="
                  << static_cast<int>(after_ninety_six_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_ninety_six_stride_set_library == nullptr
                          ? "<none>"
                          : after_ninety_six_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_ninety_six_stride_set,
            "stride=96 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_ninety_six_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=96 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=96 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=96 pixel format") == 3U,
            "stride=96 GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_ninety_six_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ninety_six_stride_get_library = boundary.library();
      const auto reached_after_ninety_six_stride_get =
          after_ninety_six_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_ninety_six_stride_get_library != nullptr &&
          after_ninety_six_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_ninety_six_stride_get) {
        std::cerr << "after stride=96 get actual reason="
                  << static_cast<int>(after_ninety_six_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_ninety_six_stride_get_library == nullptr
                          ? "<none>"
                          : after_ninety_six_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_ninety_six_stride_get,
            "stride=96 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_ninety_six_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ninety_six_stride_terminate_library =
          boundary.library();
      check(after_ninety_six_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_ninety_six_stride_terminate_library != nullptr &&
                after_ninety_six_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=96 report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_ninety_six_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ninety_six_stride_start_library = boundary.library();
      check(after_ninety_six_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_ninety_six_stride_start_library != nullptr &&
                after_ninety_six_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=96 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_ninety_six_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ninety_six_stride_report_library = boundary.library();
      const auto reached_after_ninety_six_stride_report =
          after_ninety_six_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_ninety_six_stride_report_library != nullptr &&
          after_ninety_six_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x80U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_ninety_six_stride_report) {
        std::cerr << "after stride=96 report actual reason="
                  << static_cast<int>(after_ninety_six_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_ninety_six_stride_report_library == nullptr
                          ? "<none>"
                          : after_ninety_six_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_ninety_six_stride_report,
            "stride=96 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_ninety_six_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "stride=128 RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_one_twenty_eight_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_twenty_eight_stride_set_library =
          boundary.library();
      const auto reached_after_one_twenty_eight_stride_set =
          after_one_twenty_eight_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_one_twenty_eight_stride_set_library != nullptr &&
          after_one_twenty_eight_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_one_twenty_eight_stride_set) {
        std::cerr << "after stride=128 set actual reason="
                  << static_cast<int>(after_one_twenty_eight_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_one_twenty_eight_stride_set_library == nullptr
                          ? "<none>"
                          : after_one_twenty_eight_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_one_twenty_eight_stride_set,
            "stride=128 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_one_twenty_eight_stride_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=128 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=128 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=128 pixel format") == 3U,
            "stride=128 GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_one_twenty_eight_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_twenty_eight_stride_get_library =
          boundary.library();
      const auto reached_after_one_twenty_eight_stride_get =
          after_one_twenty_eight_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_one_twenty_eight_stride_get_library != nullptr &&
          after_one_twenty_eight_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_one_twenty_eight_stride_get) {
        std::cerr << "after stride=128 get actual reason="
                  << static_cast<int>(after_one_twenty_eight_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_one_twenty_eight_stride_get_library == nullptr
                          ? "<none>"
                          : after_one_twenty_eight_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_one_twenty_eight_stride_get,
            "stride=128 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_one_twenty_eight_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_twenty_eight_stride_terminate_library =
          boundary.library();
      check(after_one_twenty_eight_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_one_twenty_eight_stride_terminate_library != nullptr &&
                after_one_twenty_eight_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=128 report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_one_twenty_eight_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_twenty_eight_stride_start_library =
          boundary.library();
      check(after_one_twenty_eight_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_one_twenty_eight_stride_start_library != nullptr &&
                after_one_twenty_eight_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=128 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_one_twenty_eight_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_one_twenty_eight_stride_report_library =
          boundary.library();
      const auto reached_after_one_twenty_eight_stride_report =
          after_one_twenty_eight_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_one_twenty_eight_stride_report_library != nullptr &&
          after_one_twenty_eight_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x1c0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_one_twenty_eight_stride_report) {
        std::cerr << "after stride=128 report actual reason="
                  << static_cast<int>(after_one_twenty_eight_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_one_twenty_eight_stride_report_library == nullptr
                          ? "<none>"
                          : after_one_twenty_eight_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_one_twenty_eight_stride_report,
            "stride=128 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_one_twenty_eight_stride_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "stride=448 RGB565 SetFrameBuf should be rejected");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_four_forty_eight_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_forty_eight_stride_set_library =
          boundary.library();
      const auto reached_after_four_forty_eight_stride_set =
          after_four_forty_eight_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_four_forty_eight_stride_set_library != nullptr &&
          after_four_forty_eight_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_four_forty_eight_stride_set) {
        std::cerr << "after stride=448 set actual reason="
                  << static_cast<int>(after_four_forty_eight_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_forty_eight_stride_set_library == nullptr
                          ? "<none>"
                          : after_four_forty_eight_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_forty_eight_stride_set,
            "stride=448 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_four_forty_eight_stride_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=448 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=448 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=448 pixel format") == 3U,
            "stride=448 GetFrameBuf did not preserve visible ABGR8888 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_four_forty_eight_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_forty_eight_stride_get_library =
          boundary.library();
      const auto reached_after_four_forty_eight_stride_get =
          after_four_forty_eight_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_four_forty_eight_stride_get_library != nullptr &&
          after_four_forty_eight_stride_get_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_four_forty_eight_stride_get) {
        std::cerr << "after stride=448 get actual reason="
                  << static_cast<int>(after_four_forty_eight_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_forty_eight_stride_get_library == nullptr
                          ? "<none>"
                          : after_four_forty_eight_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_forty_eight_stride_get,
            "stride=448 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_four_forty_eight_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_forty_eight_stride_terminate_library =
          boundary.library();
      check(after_four_forty_eight_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_four_forty_eight_stride_terminate_library != nullptr &&
                after_four_forty_eight_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=448 report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_four_forty_eight_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_forty_eight_stride_start_library =
          boundary.library();
      check(after_four_forty_eight_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_four_forty_eight_stride_start_library != nullptr &&
                after_four_forty_eight_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=448 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_four_forty_eight_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_forty_eight_stride_report_library =
          boundary.library();
      const auto reached_after_four_forty_eight_stride_report =
          after_four_forty_eight_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_four_forty_eight_stride_report_library != nullptr &&
          after_four_forty_eight_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x1e0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_four_forty_eight_stride_report) {
        std::cerr << "after stride=448 report actual reason="
                  << static_cast<int>(after_four_forty_eight_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_forty_eight_stride_report_library == nullptr
                          ? "<none>"
                          : after_four_forty_eight_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_forty_eight_stride_report,
            "stride=448 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_four_forty_eight_stride_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "stride=480 RGB565 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_four_eighty_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_eighty_stride_set_library = boundary.library();
      const auto reached_after_four_eighty_stride_set =
          after_four_eighty_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_four_eighty_stride_set_library != nullptr &&
          after_four_eighty_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_four_eighty_stride_set) {
        std::cerr << "after stride=480 set actual reason="
                  << static_cast<int>(after_four_eighty_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_eighty_stride_set_library == nullptr
                          ? "<none>"
                          : after_four_eighty_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_eighty_stride_set,
            "stride=480 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_four_eighty_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=480 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=480 stride") == 480U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=480 pixel format") == 0U,
            "stride=480 GetFrameBuf did not report pending RGB565 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_four_eighty_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_eighty_stride_get_library = boundary.library();
      const auto reached_after_four_eighty_stride_get =
          after_four_eighty_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_four_eighty_stride_get_library != nullptr &&
          after_four_eighty_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 480U && main.read_gpr(9U) == 0U;
      if (!reached_after_four_eighty_stride_get) {
        std::cerr << "after stride=480 get actual reason="
                  << static_cast<int>(after_four_eighty_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_eighty_stride_get_library == nullptr
                          ? "<none>"
                          : after_four_eighty_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_eighty_stride_get,
            "stride=480 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_four_eighty_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_eighty_stride_terminate_library =
          boundary.library();
      check(after_four_eighty_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_four_eighty_stride_terminate_library != nullptr &&
                after_four_eighty_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=480 report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_four_eighty_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_eighty_stride_start_library = boundary.library();
      check(after_four_eighty_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_four_eighty_stride_start_library != nullptr &&
                after_four_eighty_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=480 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_four_eighty_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_eighty_stride_report_library = boundary.library();
      const auto reached_after_four_eighty_stride_report =
          after_four_eighty_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_four_eighty_stride_report_library != nullptr &&
          after_four_eighty_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x200U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_four_eighty_stride_report) {
        std::cerr << "after stride=480 report actual reason="
                  << static_cast<int>(after_four_eighty_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_eighty_stride_report_library == nullptr
                          ? "<none>"
                          : after_four_eighty_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_eighty_stride_report,
            "stride=480 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_four_eighty_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "stride=512 RGB565 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_five_twelve_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_five_twelve_stride_set_library = boundary.library();
      const auto reached_after_five_twelve_stride_set =
          after_five_twelve_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_five_twelve_stride_set_library != nullptr &&
          after_five_twelve_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_five_twelve_stride_set) {
        std::cerr << "after stride=512 set actual reason="
                  << static_cast<int>(after_five_twelve_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_five_twelve_stride_set_library == nullptr
                          ? "<none>"
                          : after_five_twelve_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_five_twelve_stride_set,
            "stride=512 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_five_twelve_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=512 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=512 stride") == 512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=512 pixel format") == 0U,
            "stride=512 GetFrameBuf did not report pending RGB565 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_five_twelve_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_five_twelve_stride_get_library = boundary.library();
      const auto reached_after_five_twelve_stride_get =
          after_five_twelve_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_five_twelve_stride_get_library != nullptr &&
          after_five_twelve_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 0U;
      if (!reached_after_five_twelve_stride_get) {
        std::cerr << "after stride=512 get actual reason="
                  << static_cast<int>(after_five_twelve_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_five_twelve_stride_get_library == nullptr
                          ? "<none>"
                          : after_five_twelve_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_five_twelve_stride_get,
            "stride=512 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_five_twelve_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_five_twelve_stride_terminate_library =
          boundary.library();
      check(after_five_twelve_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_five_twelve_stride_terminate_library != nullptr &&
                after_five_twelve_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=512 report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_five_twelve_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_five_twelve_stride_start_library = boundary.library();
      check(after_five_twelve_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_five_twelve_stride_start_library != nullptr &&
                after_five_twelve_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=512 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_five_twelve_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_five_twelve_stride_report_library = boundary.library();
      const auto reached_after_five_twelve_stride_report =
          after_five_twelve_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_five_twelve_stride_report_library != nullptr &&
          after_five_twelve_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x300U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_five_twelve_stride_report) {
        std::cerr << "after stride=512 report actual reason="
                  << static_cast<int>(after_five_twelve_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_five_twelve_stride_report_library == nullptr
                          ? "<none>"
                          : after_five_twelve_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_five_twelve_stride_report,
            "stride=512 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_five_twelve_stride_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "stride=768 RGB565 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_seven_sixty_eight_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_seven_sixty_eight_stride_set_library =
          boundary.library();
      const auto reached_after_seven_sixty_eight_stride_set =
          after_seven_sixty_eight_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_seven_sixty_eight_stride_set_library != nullptr &&
          after_seven_sixty_eight_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_seven_sixty_eight_stride_set) {
        std::cerr << "after stride=768 set actual reason="
                  << static_cast<int>(after_seven_sixty_eight_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_seven_sixty_eight_stride_set_library == nullptr
                          ? "<none>"
                          : after_seven_sixty_eight_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_seven_sixty_eight_stride_set,
            "stride=768 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_seven_sixty_eight_stride_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=768 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=768 stride") == 768U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=768 pixel format") == 0U,
            "stride=768 GetFrameBuf did not report pending RGB565 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_seven_sixty_eight_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_seven_sixty_eight_stride_get_library =
          boundary.library();
      const auto reached_after_seven_sixty_eight_stride_get =
          after_seven_sixty_eight_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_seven_sixty_eight_stride_get_library != nullptr &&
          after_seven_sixty_eight_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 768U && main.read_gpr(9U) == 0U;
      if (!reached_after_seven_sixty_eight_stride_get) {
        std::cerr << "after stride=768 get actual reason="
                  << static_cast<int>(after_seven_sixty_eight_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_seven_sixty_eight_stride_get_library == nullptr
                          ? "<none>"
                          : after_seven_sixty_eight_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_seven_sixty_eight_stride_get,
            "stride=768 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_seven_sixty_eight_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_seven_sixty_eight_stride_terminate_library =
          boundary.library();
      check(after_seven_sixty_eight_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_seven_sixty_eight_stride_terminate_library != nullptr &&
                after_seven_sixty_eight_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=768 report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_seven_sixty_eight_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_seven_sixty_eight_stride_start_library =
          boundary.library();
      check(after_seven_sixty_eight_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_seven_sixty_eight_stride_start_library != nullptr &&
                after_seven_sixty_eight_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=768 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_seven_sixty_eight_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_seven_sixty_eight_stride_report_library =
          boundary.library();
      const auto reached_after_seven_sixty_eight_stride_report =
          after_seven_sixty_eight_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_seven_sixty_eight_stride_report_library != nullptr &&
          after_seven_sixty_eight_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x400U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_seven_sixty_eight_stride_report) {
        std::cerr << "after stride=768 report actual reason="
                  << static_cast<int>(
                         after_seven_sixty_eight_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_seven_sixty_eight_stride_report_library == nullptr
                          ? "<none>"
                          : after_seven_sixty_eight_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_seven_sixty_eight_stride_report,
            "stride=768 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_seven_sixty_eight_stride_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "stride=1024 RGB565 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_ten_twenty_four_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ten_twenty_four_stride_set_library =
          boundary.library();
      const auto reached_after_ten_twenty_four_stride_set =
          after_ten_twenty_four_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_ten_twenty_four_stride_set_library != nullptr &&
          after_ten_twenty_four_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_ten_twenty_four_stride_set) {
        std::cerr << "after stride=1024 set actual reason="
                  << static_cast<int>(after_ten_twenty_four_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_ten_twenty_four_stride_set_library == nullptr
                          ? "<none>"
                          : after_ten_twenty_four_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_ten_twenty_four_stride_set,
            "stride=1024 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_ten_twenty_four_stride_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=1024 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=1024 stride") == 1024U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=1024 pixel format") == 0U,
            "stride=1024 GetFrameBuf did not report pending RGB565 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_ten_twenty_four_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ten_twenty_four_stride_get_library = boundary.library();
      const auto reached_after_ten_twenty_four_stride_get =
          after_ten_twenty_four_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_ten_twenty_four_stride_get_library != nullptr &&
          after_ten_twenty_four_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 1024U && main.read_gpr(9U) == 0U;
      if (!reached_after_ten_twenty_four_stride_get) {
        std::cerr << "after stride=1024 get actual reason="
                  << static_cast<int>(after_ten_twenty_four_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_ten_twenty_four_stride_get_library == nullptr
                          ? "<none>"
                          : after_ten_twenty_four_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_ten_twenty_four_stride_get,
            "stride=1024 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_ten_twenty_four_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ten_twenty_four_stride_terminate_library =
          boundary.library();
      check(after_ten_twenty_four_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_ten_twenty_four_stride_terminate_library != nullptr &&
                after_ten_twenty_four_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=1024 report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_ten_twenty_four_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ten_twenty_four_stride_start_library =
          boundary.library();
      check(after_ten_twenty_four_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_ten_twenty_four_stride_start_library != nullptr &&
                after_ten_twenty_four_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=1024 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_ten_twenty_four_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_ten_twenty_four_stride_report_library =
          boundary.library();
      const auto reached_after_ten_twenty_four_stride_report =
          after_ten_twenty_four_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_ten_twenty_four_stride_report_library != nullptr &&
          after_ten_twenty_four_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x800U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_ten_twenty_four_stride_report) {
        std::cerr << "after stride=1024 report actual reason="
                  << static_cast<int>(after_ten_twenty_four_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_ten_twenty_four_stride_report_library == nullptr
                          ? "<none>"
                          : after_ten_twenty_four_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_ten_twenty_four_stride_report,
            "stride=1024 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_ten_twenty_four_stride_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "stride=2048 RGB565 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_twenty_forty_eight_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_twenty_forty_eight_stride_set_library =
          boundary.library();
      const auto reached_after_twenty_forty_eight_stride_set =
          after_twenty_forty_eight_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_twenty_forty_eight_stride_set_library != nullptr &&
          after_twenty_forty_eight_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_twenty_forty_eight_stride_set) {
        std::cerr << "after stride=2048 set actual reason="
                  << static_cast<int>(after_twenty_forty_eight_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_twenty_forty_eight_stride_set_library == nullptr
                          ? "<none>"
                          : after_twenty_forty_eight_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_twenty_forty_eight_stride_set,
            "stride=2048 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_twenty_forty_eight_stride_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=2048 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=2048 stride") == 2048U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=2048 pixel format") == 0U,
            "stride=2048 GetFrameBuf did not report pending RGB565 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_twenty_forty_eight_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_twenty_forty_eight_stride_get_library =
          boundary.library();
      const auto reached_after_twenty_forty_eight_stride_get =
          after_twenty_forty_eight_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_twenty_forty_eight_stride_get_library != nullptr &&
          after_twenty_forty_eight_stride_get_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 2048U && main.read_gpr(9U) == 0U;
      if (!reached_after_twenty_forty_eight_stride_get) {
        std::cerr << "after stride=2048 get actual reason="
                  << static_cast<int>(after_twenty_forty_eight_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_twenty_forty_eight_stride_get_library == nullptr
                          ? "<none>"
                          : after_twenty_forty_eight_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_twenty_forty_eight_stride_get,
            "stride=2048 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_twenty_forty_eight_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_twenty_forty_eight_stride_terminate_library =
          boundary.library();
      check(after_twenty_forty_eight_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_twenty_forty_eight_stride_terminate_library != nullptr &&
                after_twenty_forty_eight_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=2048 report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_twenty_forty_eight_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_twenty_forty_eight_stride_start_library =
          boundary.library();
      check(after_twenty_forty_eight_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_twenty_forty_eight_stride_start_library != nullptr &&
                after_twenty_forty_eight_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=2048 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_twenty_forty_eight_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_twenty_forty_eight_stride_report_library =
          boundary.library();
      const auto reached_after_twenty_forty_eight_stride_report =
          after_twenty_forty_eight_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_twenty_forty_eight_stride_report_library != nullptr &&
          after_twenty_forty_eight_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x1000U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_twenty_forty_eight_stride_report) {
        std::cerr << "after stride=2048 report actual reason="
                  << static_cast<int>(
                         after_twenty_forty_eight_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_twenty_forty_eight_stride_report_library == nullptr
                          ? "<none>"
                          : after_twenty_forty_eight_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_twenty_forty_eight_stride_report,
            "stride=2048 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_twenty_forty_eight_stride_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value ==
                    pruntime::kSceDisplayErrorInvalidAddress &&
                main.read_gpr(2U) ==
                    pruntime::kSceDisplayErrorInvalidAddress,
            "stride=4096 RGB565 SetFrameBuf should reject out-of-range VRAM");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_four_k_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_k_stride_set_library = boundary.library();
      const auto reached_after_four_k_stride_set =
          after_four_k_stride_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_four_k_stride_set_library != nullptr &&
          after_four_k_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_four_k_stride_set) {
        std::cerr << "after stride=4096 set actual reason="
                  << static_cast<int>(after_four_k_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_k_stride_set_library == nullptr
                          ? "<none>"
                          : after_four_k_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_k_stride_set,
            "stride=4096 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_four_k_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=4096 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=4096 fallback stride") ==
                    2048U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=4096 fallback format") ==
                    0U,
            "stride=4096 GetFrameBuf did not preserve pending RGB565 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_four_k_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_k_stride_get_library = boundary.library();
      const auto reached_after_four_k_stride_get =
          after_four_k_stride_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_four_k_stride_get_library != nullptr &&
          after_four_k_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidAddress &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 2048U && main.read_gpr(9U) == 0U;
      if (!reached_after_four_k_stride_get) {
        std::cerr << "after stride=4096 get actual reason="
                  << static_cast<int>(after_four_k_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_k_stride_get_library == nullptr
                          ? "<none>"
                          : after_four_k_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_k_stride_get,
            "stride=4096 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_four_k_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_k_stride_terminate_library = boundary.library();
      check(after_four_k_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_four_k_stride_terminate_library != nullptr &&
                after_four_k_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=4096 report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_four_k_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_k_stride_start_library = boundary.library();
      check(after_four_k_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_four_k_stride_start_library != nullptr &&
                after_four_k_stride_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=4096 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_four_k_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_four_k_stride_report_library = boundary.library();
      const auto reached_after_four_k_stride_report =
          after_four_k_stride_report.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_four_k_stride_report_library != nullptr &&
          after_four_k_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x8000U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_four_k_stride_report) {
        std::cerr << "after stride=4096 report actual reason="
                  << static_cast<int>(after_four_k_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_four_k_stride_report_library == nullptr
                          ? "<none>"
                          : after_four_k_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_four_k_stride_report,
            "stride=4096 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_four_k_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value ==
                    pruntime::kSceDisplayErrorInvalidAddress &&
                main.read_gpr(2U) ==
                    pruntime::kSceDisplayErrorInvalidAddress,
            "stride=32768 RGB565 SetFrameBuf should reject out-of-range VRAM");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_thirty_two_k_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_k_stride_set_library = boundary.library();
      const auto reached_after_thirty_two_k_stride_set =
          after_thirty_two_k_stride_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_thirty_two_k_stride_set_library != nullptr &&
          after_thirty_two_k_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_thirty_two_k_stride_set) {
        std::cerr << "after stride=32768 set actual reason="
                  << static_cast<int>(after_thirty_two_k_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_thirty_two_k_stride_set_library == nullptr
                          ? "<none>"
                          : after_thirty_two_k_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_thirty_two_k_stride_set,
            "stride=32768 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_thirty_two_k_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=32768 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read stride=32768 fallback stride") ==
                    2048U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read stride=32768 fallback format") ==
                    0U,
            "stride=32768 GetFrameBuf did not preserve pending RGB565 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_thirty_two_k_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_k_stride_get_library = boundary.library();
      const auto reached_after_thirty_two_k_stride_get =
          after_thirty_two_k_stride_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_thirty_two_k_stride_get_library != nullptr &&
          after_thirty_two_k_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidAddress &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 2048U && main.read_gpr(9U) == 0U;
      if (!reached_after_thirty_two_k_stride_get) {
        std::cerr << "after stride=32768 get actual reason="
                  << static_cast<int>(after_thirty_two_k_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_thirty_two_k_stride_get_library == nullptr
                          ? "<none>"
                          : after_thirty_two_k_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_thirty_two_k_stride_get,
            "stride=32768 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_thirty_two_k_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_k_stride_terminate_library =
          boundary.library();
      check(after_thirty_two_k_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_thirty_two_k_stride_terminate_library != nullptr &&
                after_thirty_two_k_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=32768 report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_thirty_two_k_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_k_stride_start_library = boundary.library();
      check(after_thirty_two_k_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_thirty_two_k_stride_start_library != nullptr &&
                after_thirty_two_k_stride_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=32768 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_thirty_two_k_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_thirty_two_k_stride_report_library = boundary.library();
      const auto reached_after_thirty_two_k_stride_report =
          after_thirty_two_k_stride_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_thirty_two_k_stride_report_library != nullptr &&
          after_thirty_two_k_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 0x01000000U &&
          main.read_gpr(6U) == 0U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_thirty_two_k_stride_report) {
        std::cerr << "after stride=32768 report actual reason="
                  << static_cast<int>(after_thirty_two_k_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_thirty_two_k_stride_report_library == nullptr
                          ? "<none>"
                          : after_thirty_two_k_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_thirty_two_k_stride_report,
            "stride=32768 report did not reach pinned next frontier");
      result = pruntime::service_display_import(
          {after_thirty_two_k_stride_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value ==
                    pruntime::kSceDisplayErrorInvalidAddress &&
                main.read_gpr(2U) ==
                    pruntime::kSceDisplayErrorInvalidAddress,
            "stride=0x01000000 RGB565 SetFrameBuf should reject out-of-range VRAM");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_large_stride_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_large_stride_set_library = boundary.library();
      const auto reached_after_large_stride_set =
          after_large_stride_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_large_stride_set_library != nullptr &&
          after_large_stride_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0xa0000000U;
      if (!reached_after_large_stride_set) {
        std::cerr << "after stride=0x01000000 set actual reason="
                  << static_cast<int>(after_large_stride_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_large_stride_set_library == nullptr
                          ? "<none>"
                          : after_large_stride_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_large_stride_set,
            "stride=0x01000000 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_large_stride_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read stride=0x01000000 top address") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(
                    *memory, main, 0x09fbfea0U,
                    "could not read stride=0x01000000 fallback stride") ==
                    2048U &&
                read_guest_word(
                    *memory, main, 0x09fbfea4U,
                    "could not read stride=0x01000000 fallback format") == 0U,
            "stride=0x01000000 GetFrameBuf did not preserve pending RGB565 state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_large_stride_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_large_stride_get_library = boundary.library();
      const auto reached_after_large_stride_get =
          after_large_stride_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_large_stride_get_library != nullptr &&
          after_large_stride_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x09fbfeccU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidAddress &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 2048U && main.read_gpr(9U) == 0U;
      if (!reached_after_large_stride_get) {
        std::cerr << "after stride=0x01000000 get actual reason="
                  << static_cast<int>(after_large_stride_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_large_stride_get_library == nullptr
                          ? "<none>"
                          : after_large_stride_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_large_stride_get,
            "stride=0x01000000 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_large_stride_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_large_stride_terminate_library = boundary.library();
      check(after_large_stride_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_large_stride_terminate_library != nullptr &&
                after_large_stride_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=0x01000000 report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_large_stride_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_large_stride_start_library = boundary.library();
      check(after_large_stride_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_large_stride_start_library != nullptr &&
                after_large_stride_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "stride=0x01000000 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_large_stride_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_large_stride_report_library = boundary.library();
      const auto reached_after_large_stride_report =
          after_large_stride_report.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_large_stride_report_library != nullptr &&
          after_large_stride_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804770U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_large_stride_report) {
        std::cerr << "after stride=0x01000000 report actual reason="
                  << static_cast<int>(after_large_stride_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_large_stride_report_library == nullptr
                          ? "<none>"
                          : after_large_stride_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_large_stride_report,
            "stride=0x01000000 report did not reach pinned ABGR8888 frontier");
      result = pruntime::service_display_import(
          {after_large_stride_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late pending ABGR8888 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_pending_abgr = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_pending_abgr_library = boundary.library();
      const auto reached_after_late_pending_abgr =
          after_late_pending_abgr.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_pending_abgr_library != nullptr &&
          after_late_pending_abgr_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804790U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_pending_abgr) {
        std::cerr << "after late pending ABGR8888 actual reason="
                  << static_cast<int>(after_late_pending_abgr.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_pending_abgr_library == nullptr
                          ? "<none>"
                          : after_late_pending_abgr_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_pending_abgr,
            "late pending ABGR8888 did not reach pinned immediate ABGR8888");
      result = pruntime::service_display_import(
          {after_late_pending_abgr_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late immediate ABGR8888 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_immediate_abgr = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_immediate_abgr_library = boundary.library();
      const auto reached_after_late_immediate_abgr =
          after_late_immediate_abgr.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_immediate_abgr_library != nullptr &&
          after_late_immediate_abgr_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x0cU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x0cU;
      if (!reached_after_late_immediate_abgr) {
        std::cerr << "after late immediate ABGR8888 actual reason="
                  << static_cast<int>(after_late_immediate_abgr.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_immediate_abgr_library == nullptr
                          ? "<none>"
                          : after_late_immediate_abgr_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_immediate_abgr,
            "late immediate ABGR8888 did not reach pinned transcript write");
      resume_from_import(main, 0x0cU);
      const std::array<std::uint32_t, 22U> late_restore_lengths{
          0x4aU, 0x48U, 0x56U, 0x48U, 0x47U, 0x46U, 0x46U, 0x47U,
          0x47U, 0x47U, 0x47U, 0x48U, 0x48U, 0x44U, 0x44U, 0x44U,
          0x46U, 0x46U, 0x4aU, 0x4bU, 0x4eU, 0x1U};
      for (const auto length : late_restore_lengths) {
        const auto write = scheduler.run(main, media_engine, *memory,
                                         interpreter, 20000U,
                                         pc::InstructionTiming{}, nullptr,
                                         &boundary);
        const auto* write_library = boundary.library();
        const auto reached_write =
            write.reason == pc::StopReason::InstructionBoundary &&
            !boundary.escaped() && write_library != nullptr &&
            write_library->name == "IoFileMgrForUser" &&
            boundary.function_nid() == kIoWriteNid &&
            main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
            main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
            main.read_gpr(6U) == length && main.read_gpr(7U) == 3U &&
            main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
            main.read_gpr(9U) == length;
        if (!reached_write) {
          std::cerr << "late restore write actual expected_len=0x" << std::hex
                    << length << " reason=" << static_cast<int>(write.reason)
                    << " escaped=" << boundary.escaped() << " lib="
                    << (write_library == nullptr ? "<none>"
                                                 : write_library->name)
                    << " nid=0x" << boundary.function_nid() << " ra=0x"
                    << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
                    << " a1=0x" << main.read_gpr(5U) << " a2=0x"
                    << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
                    << " t0=0x" << main.read_gpr(8U) << " t1=0x"
                    << main.read_gpr(9U) << std::dec << '\n';
        }
        check(reached_write,
              "late restore transcript write burst did not stay pinned");
        resume_from_import(main, length);
      }
      const auto after_late_restore_writes = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_restore_writes_library = boundary.library();
      const auto reached_after_late_restore_writes =
          after_late_restore_writes.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_restore_writes_library != nullptr &&
          after_late_restore_writes_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881cb38U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == kHarnessHeapBase + 0x51U &&
          main.read_gpr(7U) == kReschedThreadId &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 1U;
      if (!reached_after_late_restore_writes) {
        std::cerr << "after late restore writes actual reason="
                  << static_cast<int>(after_late_restore_writes.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_restore_writes_library == nullptr
                          ? "<none>"
                          : after_late_restore_writes_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_restore_writes,
            "late restore transcript writes did not reach pinned time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_restore_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_restore_terminate_library = boundary.library();
      check(after_late_restore_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_late_restore_terminate_library != nullptr &&
                after_late_restore_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "late restore report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_restore_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_restore_start_library = boundary.library();
      check(after_late_restore_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_late_restore_start_library != nullptr &&
                after_late_restore_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "late restore TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_restore_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_restore_report_library = boundary.library();
      const auto reached_after_late_restore_report =
          after_late_restore_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_restore_report_library != nullptr &&
          after_late_restore_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase + 0x88000U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_restore_report) {
        std::cerr << "after late restore report actual reason="
                  << static_cast<int>(after_late_restore_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_restore_report_library == nullptr
                          ? "<none>"
                          : after_late_restore_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_restore_report,
            "late restore report did not reach pinned offset ABGR8888 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_late_restore_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "offset immediate ABGR8888 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_offset_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_abgr_set_library = boundary.library();
      const auto reached_after_offset_abgr_set =
          after_offset_abgr_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_offset_abgr_set_library != nullptr &&
          after_offset_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_offset_abgr_set) {
        std::cerr << "after offset ABGR8888 set actual reason="
                  << static_cast<int>(after_offset_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_offset_abgr_set_library == nullptr
                          ? "<none>"
                          : after_offset_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_offset_abgr_set,
            "offset ABGR8888 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_offset_abgr_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read offset ABGR8888 top") ==
                    pmem::kVramPhysicalBase + 0x88000U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read offset ABGR8888 stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read offset ABGR8888 format") == 3U,
            "offset ABGR8888 GetFrameBuf did not report visible state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_offset_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_abgr_get_library = boundary.library();
      const auto reached_after_offset_abgr_get =
          after_offset_abgr_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_offset_abgr_get_library != nullptr &&
          after_offset_abgr_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cb44U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase + 0x88000U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_offset_abgr_get) {
        std::cerr << "after offset ABGR8888 get actual reason="
                  << static_cast<int>(after_offset_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_offset_abgr_get_library == nullptr
                          ? "<none>"
                          : after_offset_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_offset_abgr_get,
            "offset ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_offset_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_abgr_terminate_library = boundary.library();
      check(after_offset_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_offset_abgr_terminate_library != nullptr &&
                after_offset_abgr_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "offset ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_offset_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_abgr_start_library = boundary.library();
      check(after_offset_abgr_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_offset_abgr_start_library != nullptr &&
                after_offset_abgr_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "offset ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_offset_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_abgr_report_library = boundary.library();
      const auto reached_after_offset_abgr_report =
          after_offset_abgr_report.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_offset_abgr_report_library != nullptr &&
          after_offset_abgr_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase + 0x88000U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_offset_abgr_report) {
        std::cerr << "after offset ABGR report actual reason="
                  << static_cast<int>(after_offset_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_offset_abgr_report_library == nullptr
                          ? "<none>"
                          : after_offset_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_offset_abgr_report,
            "offset ABGR report did not reach pinned pending SetFrameBuf");
      result = pruntime::service_display_import(
          {after_offset_abgr_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "offset pending ABGR8888 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_offset_pending_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_pending_abgr_set_library = boundary.library();
      const auto reached_after_offset_pending_abgr_set =
          after_offset_pending_abgr_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_offset_pending_abgr_set_library != nullptr &&
          after_offset_pending_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_offset_pending_abgr_set) {
        std::cerr << "after offset pending ABGR8888 set actual reason="
                  << static_cast<int>(after_offset_pending_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_offset_pending_abgr_set_library == nullptr
                          ? "<none>"
                          : after_offset_pending_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_offset_pending_abgr_set,
            "offset pending ABGR8888 did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_offset_pending_abgr_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read offset pending ABGR8888 top") ==
                    pmem::kVramPhysicalBase + 0x88000U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read offset pending ABGR8888 stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read offset pending ABGR8888 format") ==
                    3U,
            "offset pending ABGR8888 GetFrameBuf did not report pending state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_offset_pending_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_pending_abgr_get_library = boundary.library();
      const auto reached_after_offset_pending_abgr_get =
          after_offset_pending_abgr_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_offset_pending_abgr_get_library != nullptr &&
          after_offset_pending_abgr_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cb5cU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase + 0x88000U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_offset_pending_abgr_get) {
        std::cerr << "after offset pending ABGR8888 get actual reason="
                  << static_cast<int>(after_offset_pending_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_offset_pending_abgr_get_library == nullptr
                          ? "<none>"
                          : after_offset_pending_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_offset_pending_abgr_get,
            "offset pending ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_offset_pending_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_pending_abgr_terminate_library =
          boundary.library();
      check(after_offset_pending_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_offset_pending_abgr_terminate_library != nullptr &&
                after_offset_pending_abgr_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "offset pending ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_offset_pending_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_pending_abgr_start_library = boundary.library();
      check(after_offset_pending_abgr_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_offset_pending_abgr_start_library != nullptr &&
                after_offset_pending_abgr_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "offset pending ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_offset_pending_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_offset_pending_abgr_report_library = boundary.library();
      const auto reached_after_offset_pending_abgr_report =
          after_offset_pending_abgr_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_offset_pending_abgr_report_library != nullptr &&
          after_offset_pending_abgr_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase + 0x88000U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_offset_pending_abgr_report) {
        std::cerr << "after offset pending ABGR report actual reason="
                  << static_cast<int>(after_offset_pending_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_offset_pending_abgr_report_library == nullptr
                          ? "<none>"
                          : after_offset_pending_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_offset_pending_abgr_report,
            "offset pending ABGR report did not reach pinned immediate SetFrameBuf");
      result = pruntime::service_display_import(
          {after_offset_pending_abgr_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "repeated offset immediate ABGR8888 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_repeated_offset_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_offset_abgr_set_library = boundary.library();
      const auto reached_after_repeated_offset_abgr_set =
          after_repeated_offset_abgr_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_repeated_offset_abgr_set_library != nullptr &&
          after_repeated_offset_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_repeated_offset_abgr_set) {
        std::cerr << "after repeated offset ABGR8888 set actual reason="
                  << static_cast<int>(after_repeated_offset_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_repeated_offset_abgr_set_library == nullptr
                          ? "<none>"
                          : after_repeated_offset_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_repeated_offset_abgr_set,
            "repeated offset ABGR8888 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_repeated_offset_abgr_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read repeated offset ABGR8888 top") ==
                    pmem::kVramPhysicalBase + 0x88000U &&
                read_guest_word(
                    *memory, main, 0x09fbfea0U,
                    "could not read repeated offset ABGR8888 stride") == 512U &&
                read_guest_word(
                    *memory, main, 0x09fbfea4U,
                    "could not read repeated offset ABGR8888 format") == 3U,
            "repeated offset ABGR8888 GetFrameBuf did not report visible state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_repeated_offset_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_offset_abgr_get_library = boundary.library();
      const auto reached_after_repeated_offset_abgr_get =
          after_repeated_offset_abgr_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_repeated_offset_abgr_get_library != nullptr &&
          after_repeated_offset_abgr_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cb70U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase + 0x88000U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_repeated_offset_abgr_get) {
        std::cerr << "after repeated offset ABGR8888 get actual reason="
                  << static_cast<int>(after_repeated_offset_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_repeated_offset_abgr_get_library == nullptr
                          ? "<none>"
                          : after_repeated_offset_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_repeated_offset_abgr_get,
            "repeated offset ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_repeated_offset_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_offset_abgr_terminate_library =
          boundary.library();
      check(after_repeated_offset_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_repeated_offset_abgr_terminate_library != nullptr &&
                after_repeated_offset_abgr_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "repeated offset ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_repeated_offset_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_offset_abgr_start_library = boundary.library();
      check(after_repeated_offset_abgr_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_repeated_offset_abgr_start_library != nullptr &&
                after_repeated_offset_abgr_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "repeated offset ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_repeated_offset_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_repeated_offset_abgr_report_library =
          boundary.library();
      const auto reached_after_repeated_offset_abgr_report =
          after_repeated_offset_abgr_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_repeated_offset_abgr_report_library != nullptr &&
          after_repeated_offset_abgr_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase + 0x88004U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_repeated_offset_abgr_report) {
        std::cerr << "after repeated offset ABGR report actual reason="
                  << static_cast<int>(after_repeated_offset_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_repeated_offset_abgr_report_library == nullptr
                          ? "<none>"
                          : after_repeated_offset_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_repeated_offset_abgr_report,
            "repeated offset report did not reach pinned shifted SetFrameBuf");
      result = pruntime::service_display_import(
          {after_repeated_offset_abgr_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "shifted offset immediate ABGR8888 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_shifted_offset_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_shifted_offset_abgr_set_library = boundary.library();
      const auto reached_after_shifted_offset_abgr_set =
          after_shifted_offset_abgr_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_shifted_offset_abgr_set_library != nullptr &&
          after_shifted_offset_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_shifted_offset_abgr_set) {
        std::cerr << "after shifted offset ABGR8888 set actual reason="
                  << static_cast<int>(after_shifted_offset_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_shifted_offset_abgr_set_library == nullptr
                          ? "<none>"
                          : after_shifted_offset_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_shifted_offset_abgr_set,
            "shifted offset ABGR8888 did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_shifted_offset_abgr_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read shifted offset ABGR8888 top") ==
                    pmem::kVramPhysicalBase + 0x88004U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read shifted offset ABGR8888 stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read shifted offset ABGR8888 format") ==
                    3U,
            "shifted offset ABGR8888 GetFrameBuf did not report visible state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_shifted_offset_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_shifted_offset_abgr_get_library = boundary.library();
      const auto reached_after_shifted_offset_abgr_get =
          after_shifted_offset_abgr_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_shifted_offset_abgr_get_library != nullptr &&
          after_shifted_offset_abgr_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cb94U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase + 0x88004U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_shifted_offset_abgr_get) {
        std::cerr << "after shifted offset ABGR8888 get actual reason="
                  << static_cast<int>(after_shifted_offset_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_shifted_offset_abgr_get_library == nullptr
                          ? "<none>"
                          : after_shifted_offset_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_shifted_offset_abgr_get,
            "shifted offset ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_shifted_offset_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_shifted_offset_abgr_terminate_library =
          boundary.library();
      check(after_shifted_offset_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_shifted_offset_abgr_terminate_library != nullptr &&
                after_shifted_offset_abgr_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "shifted offset ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_shifted_offset_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_shifted_offset_abgr_start_library = boundary.library();
      check(after_shifted_offset_abgr_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_shifted_offset_abgr_start_library != nullptr &&
                after_shifted_offset_abgr_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "shifted offset ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_shifted_offset_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_shifted_offset_abgr_report_library = boundary.library();
      const auto reached_after_shifted_offset_abgr_report =
          after_shifted_offset_abgr_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_shifted_offset_abgr_report_library != nullptr &&
          after_shifted_offset_abgr_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase + 0x88010U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_shifted_offset_abgr_report) {
        std::cerr << "after shifted offset ABGR report actual reason="
                  << static_cast<int>(after_shifted_offset_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_shifted_offset_abgr_report_library == nullptr
                          ? "<none>"
                          : after_shifted_offset_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_shifted_offset_abgr_report,
            "shifted offset report did not reach pinned 0x04088010 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_shifted_offset_abgr_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "0x04088010 immediate ABGR8888 SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_second_shifted_offset_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_second_shifted_offset_abgr_set_library =
          boundary.library();
      const auto reached_after_second_shifted_offset_abgr_set =
          after_second_shifted_offset_abgr_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_second_shifted_offset_abgr_set_library != nullptr &&
          after_second_shifted_offset_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_second_shifted_offset_abgr_set) {
        std::cerr << "after 0x04088010 ABGR8888 set actual reason="
                  << static_cast<int>(after_second_shifted_offset_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_second_shifted_offset_abgr_set_library == nullptr
                          ? "<none>"
                          : after_second_shifted_offset_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_second_shifted_offset_abgr_set,
            "0x04088010 ABGR8888 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_second_shifted_offset_abgr_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read 0x04088010 ABGR8888 top") ==
                    pmem::kVramPhysicalBase + 0x88010U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read 0x04088010 ABGR8888 stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read 0x04088010 ABGR8888 format") ==
                    3U,
            "0x04088010 ABGR8888 GetFrameBuf did not report visible state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_second_shifted_offset_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_second_shifted_offset_abgr_get_library =
          boundary.library();
      const auto reached_after_second_shifted_offset_abgr_get =
          after_second_shifted_offset_abgr_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_second_shifted_offset_abgr_get_library != nullptr &&
          after_second_shifted_offset_abgr_get_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cbb0U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase + 0x88010U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_second_shifted_offset_abgr_get) {
        std::cerr << "after 0x04088010 ABGR8888 get actual reason="
                  << static_cast<int>(after_second_shifted_offset_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_second_shifted_offset_abgr_get_library == nullptr
                          ? "<none>"
                          : after_second_shifted_offset_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_second_shifted_offset_abgr_get,
            "0x04088010 ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_second_shifted_offset_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_second_shifted_offset_abgr_terminate_library =
          boundary.library();
      check(after_second_shifted_offset_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_second_shifted_offset_abgr_terminate_library != nullptr &&
                after_second_shifted_offset_abgr_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x04088010 ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_second_shifted_offset_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_second_shifted_offset_abgr_start_library =
          boundary.library();
      check(after_second_shifted_offset_abgr_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_second_shifted_offset_abgr_start_library != nullptr &&
                after_second_shifted_offset_abgr_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x04088010 ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_second_shifted_offset_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_second_shifted_offset_abgr_report_library =
          boundary.library();
      const auto reached_after_second_shifted_offset_abgr_report =
          after_second_shifted_offset_abgr_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_second_shifted_offset_abgr_report_library != nullptr &&
          after_second_shifted_offset_abgr_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0x44088000U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_second_shifted_offset_abgr_report) {
        std::cerr << "after 0x04088010 ABGR thread restart actual reason="
                  << static_cast<int>(
                         after_second_shifted_offset_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_second_shifted_offset_abgr_report_library == nullptr
                          ? "<none>"
                          : after_second_shifted_offset_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_second_shifted_offset_abgr_report,
            "0x04088010 ABGR report did not reach pinned 0x44088000 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_second_shifted_offset_abgr_report_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "0x44088000 ABGR8888 SetFrameBuf alias should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_high_alias_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_alias_abgr_set_library = boundary.library();
      const auto reached_after_high_alias_abgr_set =
          after_high_alias_abgr_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_high_alias_abgr_set_library != nullptr &&
          after_high_alias_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_high_alias_abgr_set) {
        std::cerr << "after 0x44088000 ABGR8888 set actual reason="
                  << static_cast<int>(after_high_alias_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_high_alias_abgr_set_library == nullptr
                          ? "<none>"
                          : after_high_alias_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_high_alias_abgr_set,
            "0x44088000 ABGR8888 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_high_alias_abgr_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read 0x44088000 alias top") ==
                    0x44088000U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read 0x44088000 alias stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read 0x44088000 alias format") ==
                    3U,
            "0x44088000 ABGR8888 GetFrameBuf did not report alias state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_high_alias_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_alias_abgr_get_library = boundary.library();
      const auto reached_after_high_alias_abgr_get =
          after_high_alias_abgr_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_high_alias_abgr_get_library != nullptr &&
          after_high_alias_abgr_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cbc8U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == 0x44088000U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_high_alias_abgr_get) {
        std::cerr << "after 0x44088000 ABGR8888 get actual reason="
                  << static_cast<int>(after_high_alias_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_high_alias_abgr_get_library == nullptr
                          ? "<none>"
                          : after_high_alias_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_high_alias_abgr_get,
            "0x44088000 ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_high_alias_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_alias_abgr_terminate_library = boundary.library();
      check(after_high_alias_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_high_alias_abgr_terminate_library != nullptr &&
                after_high_alias_abgr_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x44088000 ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_high_alias_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_alias_abgr_start_library = boundary.library();
      check(after_high_alias_abgr_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_high_alias_abgr_start_library != nullptr &&
                after_high_alias_abgr_start_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x44088000 ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_high_alias_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_alias_abgr_report_library = boundary.library();
      const auto reached_after_high_alias_abgr_report =
          after_high_alias_abgr_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_high_alias_abgr_report_library != nullptr &&
          after_high_alias_abgr_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0x08800000U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_high_alias_abgr_report) {
        std::cerr << "after 0x44088000 ABGR thread restart actual reason="
                  << static_cast<int>(after_high_alias_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_high_alias_abgr_report_library == nullptr
                          ? "<none>"
                          : after_high_alias_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_high_alias_abgr_report,
            "0x44088000 ABGR report did not reach pinned 0x08800000 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_high_alias_abgr_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value ==
                    pruntime::kSceDisplayErrorInvalidAddress &&
                main.read_gpr(2U) ==
                    pruntime::kSceDisplayErrorInvalidAddress,
            "0x08800000 ABGR8888 SetFrameBuf should reject main RAM address");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_main_ram_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_main_ram_abgr_set_library = boundary.library();
      const auto reached_after_main_ram_abgr_set =
          after_main_ram_abgr_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_main_ram_abgr_set_library != nullptr &&
          after_main_ram_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_main_ram_abgr_set) {
        std::cerr << "after 0x08800000 ABGR8888 set actual reason="
                  << static_cast<int>(after_main_ram_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_main_ram_abgr_set_library == nullptr
                          ? "<none>"
                          : after_main_ram_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_main_ram_abgr_set,
            "0x08800000 ABGR8888 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_main_ram_abgr_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read 0x08800000 fallback top") ==
                    0x44088000U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read 0x08800000 fallback stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read 0x08800000 fallback format") ==
                    3U,
            "0x08800000 ABGR8888 GetFrameBuf did not preserve alias state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_main_ram_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_main_ram_abgr_get_library = boundary.library();
      const auto reached_after_main_ram_abgr_get =
          after_main_ram_abgr_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_main_ram_abgr_get_library != nullptr &&
          after_main_ram_abgr_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881cbe0U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidAddress &&
          main.read_gpr(7U) == 0x44088000U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_main_ram_abgr_get) {
        std::cerr << "after 0x08800000 ABGR8888 get actual reason="
                  << static_cast<int>(after_main_ram_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_main_ram_abgr_get_library == nullptr
                          ? "<none>"
                          : after_main_ram_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_main_ram_abgr_get,
            "0x08800000 ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_main_ram_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_main_ram_abgr_terminate_library = boundary.library();
      check(after_main_ram_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_main_ram_abgr_terminate_library != nullptr &&
                after_main_ram_abgr_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x08800000 ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_main_ram_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_main_ram_abgr_start_library = boundary.library();
      check(after_main_ram_abgr_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_main_ram_abgr_start_library != nullptr &&
                after_main_ram_abgr_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x08800000 ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_main_ram_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_main_ram_abgr_report_library = boundary.library();
      const auto reached_after_main_ram_abgr_report =
          after_main_ram_abgr_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_main_ram_abgr_report_library != nullptr &&
          after_main_ram_abgr_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0x00100000U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_main_ram_abgr_report) {
        std::cerr << "after 0x08800000 ABGR thread restart actual reason="
                  << static_cast<int>(after_main_ram_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_main_ram_abgr_report_library == nullptr
                          ? "<none>"
                          : after_main_ram_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_main_ram_abgr_report,
            "0x08800000 ABGR report did not reach pinned 0x00100000 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_main_ram_abgr_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value ==
                    pruntime::kSceDisplayErrorInvalidAddress &&
                main.read_gpr(2U) ==
                    pruntime::kSceDisplayErrorInvalidAddress,
            "0x00100000 ABGR8888 SetFrameBuf should reject invalid address");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_low_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_low_abgr_set_library = boundary.library();
      const auto reached_after_low_abgr_set =
          after_low_abgr_set.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_low_abgr_set_library != nullptr &&
          after_low_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_low_abgr_set) {
        std::cerr << "after 0x00100000 ABGR8888 set actual reason="
                  << static_cast<int>(after_low_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_low_abgr_set_library == nullptr
                          ? "<none>"
                          : after_low_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_low_abgr_set,
            "0x00100000 ABGR8888 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_low_abgr_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read 0x00100000 fallback top") ==
                    0x44088000U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read 0x00100000 fallback stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read 0x00100000 fallback format") ==
                    3U,
            "0x00100000 ABGR8888 GetFrameBuf did not preserve alias state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_low_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_low_abgr_get_library = boundary.library();
      const auto reached_after_low_abgr_get =
          after_low_abgr_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_low_abgr_get_library != nullptr &&
          after_low_abgr_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881cbf4U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidAddress &&
          main.read_gpr(7U) == 0x44088000U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_low_abgr_get) {
        std::cerr << "after 0x00100000 ABGR8888 get actual reason="
                  << static_cast<int>(after_low_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_low_abgr_get_library == nullptr
                          ? "<none>"
                          : after_low_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_low_abgr_get,
            "0x00100000 ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_low_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_low_abgr_terminate_library = boundary.library();
      check(after_low_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_low_abgr_terminate_library != nullptr &&
                after_low_abgr_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x00100000 ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_low_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_low_abgr_start_library = boundary.library();
      check(after_low_abgr_start.reason == pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_low_abgr_start_library != nullptr &&
                after_low_abgr_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x00100000 ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_low_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_low_abgr_report_library = boundary.library();
      const auto reached_after_low_abgr_report =
          after_low_abgr_report.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_low_abgr_report_library != nullptr &&
          after_low_abgr_report_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0x06800000U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_low_abgr_report) {
        std::cerr << "after 0x00100000 ABGR thread restart actual reason="
                  << static_cast<int>(after_low_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_low_abgr_report_library == nullptr
                          ? "<none>"
                          : after_low_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_low_abgr_report,
            "0x00100000 ABGR report did not reach pinned 0x06800000 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_low_abgr_report_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                result.return_value ==
                    pruntime::kSceDisplayErrorInvalidAddress &&
                main.read_gpr(2U) ==
                    pruntime::kSceDisplayErrorInvalidAddress,
            "0x06800000 ABGR8888 SetFrameBuf should reject invalid address");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_high_main_abgr_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_main_abgr_set_library = boundary.library();
      const auto reached_after_high_main_abgr_set =
          after_high_main_abgr_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_high_main_abgr_set_library != nullptr &&
          after_high_main_abgr_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_high_main_abgr_set) {
        std::cerr << "after 0x06800000 ABGR8888 set actual reason="
                  << static_cast<int>(after_high_main_abgr_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_high_main_abgr_set_library == nullptr
                          ? "<none>"
                          : after_high_main_abgr_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_high_main_abgr_set,
            "0x06800000 ABGR8888 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_high_main_abgr_set_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read 0x06800000 fallback top") ==
                    0x44088000U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read 0x06800000 fallback stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read 0x06800000 fallback format") ==
                    3U,
            "0x06800000 ABGR8888 GetFrameBuf did not preserve alias state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_high_main_abgr_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_main_abgr_get_library = boundary.library();
      const auto reached_after_high_main_abgr_get =
          after_high_main_abgr_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_high_main_abgr_get_library != nullptr &&
          after_high_main_abgr_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881cc10U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidAddress &&
          main.read_gpr(7U) == 0x44088000U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_high_main_abgr_get) {
        std::cerr << "after 0x06800000 ABGR8888 get actual reason="
                  << static_cast<int>(after_high_main_abgr_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_high_main_abgr_get_library == nullptr
                          ? "<none>"
                          : after_high_main_abgr_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_high_main_abgr_get,
            "0x06800000 ABGR8888 GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_high_main_abgr_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 1000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_main_abgr_terminate_library = boundary.library();
      check(after_high_main_abgr_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_high_main_abgr_terminate_library != nullptr &&
                after_high_main_abgr_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManTerminateThreadNid &&
                main.read_gpr(31U) == 0x08804eccU &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x06800000 ABGR report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_high_main_abgr_start = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_main_abgr_start_library = boundary.library();
      check(after_high_main_abgr_start.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_high_main_abgr_start_library != nullptr &&
                after_high_main_abgr_start_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "0x06800000 ABGR TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_high_main_abgr_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_high_main_abgr_report_library = boundary.library();
      const auto reached_after_high_main_abgr_report =
          after_high_main_abgr_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_high_main_abgr_report_library != nullptr &&
          after_high_main_abgr_report_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x0dU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x0dU;
      if (!reached_after_high_main_abgr_report) {
        std::cerr << "after 0x06800000 ABGR thread restart actual reason="
                  << static_cast<int>(after_high_main_abgr_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_high_main_abgr_report_library == nullptr
                          ? "<none>"
                          : after_high_main_abgr_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_high_main_abgr_report,
            "0x06800000 ABGR report did not reach pinned transcript write frontier");
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_transcript_write_library = boundary.library();
      const auto reached_after_probe_transcript_write =
          after_probe_transcript_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_transcript_write_library != nullptr &&
          after_probe_transcript_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x48U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x48U;
      if (!reached_after_probe_transcript_write) {
        std::cerr << "after restarted probe transcript write actual reason="
                  << static_cast<int>(after_probe_transcript_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_probe_transcript_write_library == nullptr
                          ? "<none>"
                          : after_probe_transcript_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_transcript_write,
            "restarted probe transcript write did not reach pinned next write");
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_second_transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_second_transcript_write_library =
          boundary.library();
      const auto reached_after_probe_second_transcript_write =
          after_probe_second_transcript_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_second_transcript_write_library != nullptr &&
          after_probe_second_transcript_write_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x46U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x46U;
      if (!reached_after_probe_second_transcript_write) {
        std::cerr
            << "after restarted probe second transcript write actual reason="
            << static_cast<int>(after_probe_second_transcript_write.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_probe_second_transcript_write_library == nullptr
                    ? "<none>"
                    : after_probe_second_transcript_write_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_second_transcript_write,
            "restarted probe second transcript write did not reach pinned next write");
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_third_transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_third_transcript_write_library =
          boundary.library();
      const auto reached_after_probe_third_transcript_write =
          after_probe_third_transcript_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_third_transcript_write_library != nullptr &&
          after_probe_third_transcript_write_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x54U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x54U;
      if (!reached_after_probe_third_transcript_write) {
        std::cerr
            << "after restarted probe third transcript write actual reason="
            << static_cast<int>(after_probe_third_transcript_write.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_probe_third_transcript_write_library == nullptr
                    ? "<none>"
                    : after_probe_third_transcript_write_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_third_transcript_write,
            "restarted probe third transcript write did not reach pinned next write");
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_fourth_transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_fourth_transcript_write_library =
          boundary.library();
      const auto reached_after_probe_fourth_transcript_write =
          after_probe_fourth_transcript_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_fourth_transcript_write_library != nullptr &&
          after_probe_fourth_transcript_write_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x4dU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x4dU;
      if (!reached_after_probe_fourth_transcript_write) {
        std::cerr
            << "after restarted probe fourth transcript write actual reason="
            << static_cast<int>(after_probe_fourth_transcript_write.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_probe_fourth_transcript_write_library == nullptr
                    ? "<none>"
                    : after_probe_fourth_transcript_write_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_fourth_transcript_write,
            "restarted probe fourth transcript write did not reach pinned next write");
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_fifth_transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_fifth_transcript_write_library =
          boundary.library();
      const auto reached_after_probe_fifth_transcript_write =
          after_probe_fifth_transcript_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_fifth_transcript_write_library != nullptr &&
          after_probe_fifth_transcript_write_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x4bU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x4bU;
      if (!reached_after_probe_fifth_transcript_write) {
        std::cerr
            << "after restarted probe fifth transcript write actual reason="
            << static_cast<int>(after_probe_fifth_transcript_write.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_probe_fifth_transcript_write_library == nullptr
                    ? "<none>"
                    : after_probe_fifth_transcript_write_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_fifth_transcript_write,
            "restarted probe fifth transcript write did not reach pinned next write");
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_sixth_transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_sixth_transcript_write_library =
          boundary.library();
      const auto reached_after_probe_sixth_transcript_write =
          after_probe_sixth_transcript_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_sixth_transcript_write_library != nullptr &&
          after_probe_sixth_transcript_write_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x4bU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x4bU;
      if (!reached_after_probe_sixth_transcript_write) {
        std::cerr
            << "after restarted probe sixth transcript write actual reason="
            << static_cast<int>(after_probe_sixth_transcript_write.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_probe_sixth_transcript_write_library == nullptr
                    ? "<none>"
                    : after_probe_sixth_transcript_write_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_sixth_transcript_write,
            "restarted probe sixth transcript write did not reach pinned next write");
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_seventh_transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_seventh_transcript_write_library =
          boundary.library();
      const auto reached_after_probe_seventh_transcript_write =
          after_probe_seventh_transcript_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_seventh_transcript_write_library != nullptr &&
          after_probe_seventh_transcript_write_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x4aU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x4aU;
      if (!reached_after_probe_seventh_transcript_write) {
        std::cerr
            << "after restarted probe seventh transcript write actual reason="
            << static_cast<int>(after_probe_seventh_transcript_write.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_probe_seventh_transcript_write_library == nullptr
                    ? "<none>"
                    : after_probe_seventh_transcript_write_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_seventh_transcript_write,
            "restarted probe seventh transcript write did not reach pinned next write");
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_eighth_transcript_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_eighth_transcript_write_library =
          boundary.library();
      const auto reached_after_probe_eighth_transcript_write =
          after_probe_eighth_transcript_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_eighth_transcript_write_library != nullptr &&
          after_probe_eighth_transcript_write_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x51U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 0x51U;
      if (!reached_after_probe_eighth_transcript_write) {
        std::cerr
            << "after restarted probe eighth transcript write actual reason="
            << static_cast<int>(after_probe_eighth_transcript_write.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_probe_eighth_transcript_write_library == nullptr
                    ? "<none>"
                    : after_probe_eighth_transcript_write_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_eighth_transcript_write,
            "restarted probe eighth transcript write did not reach pinned next write");
      const std::array<std::uint32_t, 2U> probe_tail_lengths{0x4eU, 0x1U};
      for (const auto length : probe_tail_lengths) {
        resume_from_import(main, main.read_gpr(6U));
        const auto after_probe_tail_write = scheduler.run(
            main, media_engine, *memory, interpreter, 20000U,
            pc::InstructionTiming{}, nullptr, &boundary);
        const auto* after_probe_tail_write_library = boundary.library();
        const auto reached_after_probe_tail_write =
            after_probe_tail_write.reason ==
                pc::StopReason::InstructionBoundary &&
            !boundary.escaped() && after_probe_tail_write_library != nullptr &&
            after_probe_tail_write_library->name == "IoFileMgrForUser" &&
            boundary.function_nid() == kIoWriteNid &&
            main.read_gpr(31U) == 0x0880e364U &&
            main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0x08840050U &&
            main.read_gpr(6U) == length && main.read_gpr(7U) == 3U &&
            main.read_gpr(8U) == 0x08840050U &&
            main.read_gpr(9U) == length;
        if (!reached_after_probe_tail_write) {
          std::cerr << "restarted probe tail write actual expected_len=0x"
                    << std::hex << length << " reason="
                    << std::dec
                    << static_cast<int>(after_probe_tail_write.reason)
                    << " escaped=" << boundary.escaped() << " lib="
                    << (after_probe_tail_write_library == nullptr
                            ? "<none>"
                            : after_probe_tail_write_library->name)
                    << " nid=0x" << std::hex << boundary.function_nid()
                    << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                    << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                    << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                    << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                    << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
        }
        check(reached_after_probe_tail_write,
              "restarted probe transcript tail did not stay on pinned IoWrite frontier");
      }
      resume_from_import(main, main.read_gpr(6U));
      const auto after_probe_tail_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_tail_time_library = boundary.library();
      const auto reached_after_probe_tail_time =
          after_probe_tail_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_probe_tail_time_library != nullptr &&
          after_probe_tail_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881cc28U &&
          main.read_gpr(5U) == 0x08840050U &&
          main.read_gpr(6U) == 0x08840051U &&
          main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == 0x08840050U && main.read_gpr(9U) == 1U;
      if (!reached_after_probe_tail_time) {
        std::cerr << "after restarted probe transcript tail actual reason="
                  << static_cast<int>(after_probe_tail_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_probe_tail_time_library == nullptr
                          ? "<none>"
                          : after_probe_tail_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_tail_time,
            "restarted probe transcript tail did not reach pinned time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_probe_tail_time_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_tail_time_report_library = boundary.library();
      const auto reached_after_probe_tail_time_report =
          after_probe_tail_time_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_tail_time_report_library != nullptr &&
          after_probe_tail_time_report_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId;
      if (!reached_after_probe_tail_time_report) {
        std::cerr << "after restarted probe transcript time actual reason="
                  << static_cast<int>(after_probe_tail_time_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_probe_tail_time_report_library == nullptr
                          ? "<none>"
                          : after_probe_tail_time_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_tail_time_report,
            "restarted probe transcript time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_probe_tail_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_tail_terminate_library = boundary.library();
      check(after_probe_tail_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_probe_tail_terminate_library != nullptr &&
                after_probe_tail_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "restarted probe TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_probe_tail_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_tail_start_library = boundary.library();
      const auto reached_after_probe_tail_start =
          after_probe_tail_start.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_probe_tail_start_library != nullptr &&
          after_probe_tail_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0U && main.read_gpr(5U) == 512U &&
          main.read_gpr(6U) == 3U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_probe_tail_start) {
        std::cerr << "after restarted probe StartThread actual reason="
                  << static_cast<int>(after_probe_tail_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_probe_tail_start_library == nullptr
                          ? "<none>"
                          : after_probe_tail_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_tail_start,
            "restarted probe StartThread did not reach pinned display-off SetFrameBuf");
      result = pruntime::service_display_import(
          {after_probe_tail_start_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "restarted probe display-off SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_probe_display_off_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_display_off_set_library = boundary.library();
      const auto reached_after_probe_display_off_set =
          after_probe_display_off_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_display_off_set_library != nullptr &&
          after_probe_display_off_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_probe_display_off_set) {
        std::cerr << "after restarted probe display-off set actual reason="
                  << static_cast<int>(after_probe_display_off_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_probe_display_off_set_library == nullptr
                          ? "<none>"
                          : after_probe_display_off_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_display_off_set,
            "restarted probe display-off SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_probe_display_off_set_library->name, boundary.function_nid()},
          main, *memory, display);
      const auto display_off_top = read_guest_word(
          *memory, main, 0x09fbfe9cU, "could not read display-off top");
      const auto display_off_stride = read_guest_word(
          *memory, main, 0x09fbfea0U, "could not read display-off stride");
      const auto display_off_format = read_guest_word(
          *memory, main, 0x09fbfea4U, "could not read display-off format");
      const auto display_off_get_reported =
          result.status == pruntime::DisplayImportServiceStatus::Handled &&
          main.read_gpr(2U) == pruntime::kSceDisplayOk &&
          display_off_top == 0U && display_off_stride == 512U &&
          display_off_format == 3U;
      if (!display_off_get_reported) {
        std::cerr << "display-off query actual status="
                  << static_cast<int>(result.status) << " v0=0x" << std::hex
                  << main.read_gpr(2U) << " top=0x" << display_off_top
                  << " stride=0x" << display_off_stride << " format=0x"
                  << display_off_format << std::dec << '\n';
      }
      check(display_off_get_reported,
            "restarted probe display-off GetFrameBuf did not report display-off state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_probe_display_off_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_display_off_get_library = boundary.library();
      const auto reached_after_probe_display_off_get =
          after_probe_display_off_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_display_off_get_library != nullptr &&
          after_probe_display_off_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cc38U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_probe_display_off_get) {
        std::cerr << "after restarted probe display-off get actual reason="
                  << static_cast<int>(after_probe_display_off_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_probe_display_off_get_library == nullptr
                          ? "<none>"
                          : after_probe_display_off_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_display_off_get,
            "restarted probe display-off GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_probe_display_off_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_probe_display_off_report_library = boundary.library();
      const auto reached_after_probe_display_off_report =
          after_probe_display_off_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_probe_display_off_report_library != nullptr &&
          after_probe_display_off_report_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId;
      if (!reached_after_probe_display_off_report) {
        std::cerr << "after restarted probe display-off report actual reason="
                  << static_cast<int>(after_probe_display_off_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_probe_display_off_report_library == nullptr
                          ? "<none>"
                          : after_probe_display_off_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_probe_display_off_report,
            "restarted display-off report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_display_off_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_display_off_terminate_library = boundary.library();
      check(after_display_off_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_display_off_terminate_library != nullptr &&
                after_display_off_terminate_library->name == "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "restarted display-off TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_display_off_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_display_off_start_library = boundary.library();
      const auto reached_after_display_off_start =
          after_display_off_start.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_display_off_start_library != nullptr &&
          after_display_off_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0U && main.read_gpr(5U) == 512U &&
          main.read_gpr(6U) == 3U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_display_off_start) {
        std::cerr << "after restarted display-off StartThread actual reason="
                  << static_cast<int>(after_display_off_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_display_off_start_library == nullptr
                          ? "<none>"
                          : after_display_off_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_display_off_start,
            "restarted display-off StartThread did not reach pinned pending display-off SetFrameBuf");
      result = pruntime::service_display_import(
          {after_display_off_start_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "pending restarted display-off SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_display_off_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_display_off_set_library = boundary.library();
      const auto reached_after_pending_display_off_set =
          after_pending_display_off_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_display_off_set_library != nullptr &&
          after_pending_display_off_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_display_off_set) {
        std::cerr << "after pending restarted display-off set actual reason="
                  << static_cast<int>(after_pending_display_off_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_display_off_set_library == nullptr
                          ? "<none>"
                          : after_pending_display_off_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_display_off_set,
            "pending restarted display-off SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_pending_display_off_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read pending display-off top") ==
                    0U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read pending display-off stride") ==
                    512U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read pending display-off format") ==
                    3U,
            "pending restarted display-off GetFrameBuf did not report display-off state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_display_off_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_display_off_get_library = boundary.library();
      const auto reached_after_pending_display_off_get =
          after_pending_display_off_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_display_off_get_library != nullptr &&
          after_pending_display_off_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cc4cU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_pending_display_off_get) {
        std::cerr << "after pending restarted display-off get actual reason="
                  << static_cast<int>(after_pending_display_off_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_display_off_get_library == nullptr
                          ? "<none>"
                          : after_pending_display_off_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_display_off_get,
            "pending restarted display-off GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_pending_display_off_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_display_off_report_library = boundary.library();
      const auto reached_after_pending_display_off_report =
          after_pending_display_off_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_display_off_report_library != nullptr &&
          after_pending_display_off_report_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId;
      if (!reached_after_pending_display_off_report) {
        std::cerr << "after pending restarted display-off report actual reason="
                  << static_cast<int>(after_pending_display_off_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_display_off_report_library == nullptr
                          ? "<none>"
                          : after_pending_display_off_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_display_off_report,
            "pending restarted display-off report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_pending_display_off_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 4000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_display_off_terminate_library =
          boundary.library();
      check(after_pending_display_off_terminate.reason ==
                    pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_pending_display_off_terminate_library != nullptr &&
                after_pending_display_off_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId,
            "pending restarted display-off TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_pending_display_off_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_display_off_start_library = boundary.library();
      const auto reached_after_pending_display_off_start =
          after_pending_display_off_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_display_off_start_library != nullptr &&
          after_pending_display_off_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804978U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_display_off_start) {
        std::cerr << "after pending restarted display-off StartThread actual reason="
                  << static_cast<int>(after_pending_display_off_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_display_off_start_library == nullptr
                          ? "<none>"
                          : after_pending_display_off_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_display_off_start,
            "pending restarted display-off StartThread did not reach pinned late pending ABGR restore");
      result = pruntime::service_display_import(
          {after_pending_display_off_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late pending ABGR restore SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_pending_restore = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_pending_restore_library = boundary.library();
      const auto reached_after_late_pending_restore =
          after_late_pending_restore.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_pending_restore_library != nullptr &&
          after_late_pending_restore_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804998U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_pending_restore) {
        std::cerr << "after late pending ABGR restore actual reason="
                  << static_cast<int>(after_late_pending_restore.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_pending_restore_library == nullptr
                          ? "<none>"
                          : after_late_pending_restore_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_pending_restore,
            "late pending ABGR restore did not reach pinned immediate restore");
      result = pruntime::service_display_import(
          {after_late_pending_restore_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late immediate ABGR restore SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_immediate_restore = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_immediate_restore_library = boundary.library();
      const auto reached_after_late_immediate_restore =
          after_late_immediate_restore.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_immediate_restore_library != nullptr &&
          after_late_immediate_restore_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0U && main.read_gpr(5U) == 0U &&
          main.read_gpr(6U) == 3U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_immediate_restore) {
        std::cerr << "after late immediate ABGR restore actual reason="
                  << static_cast<int>(after_late_immediate_restore.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_immediate_restore_library == nullptr
                          ? "<none>"
                          : after_late_immediate_restore_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_immediate_restore,
            "late immediate ABGR restore did not reach pinned zero-stride display-off SetFrameBuf");
      result = pruntime::service_display_import(
          {after_late_immediate_restore_library->name, boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "zero-stride display-off SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_zero_stride_display_off_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_display_off_set_library = boundary.library();
      const auto reached_after_zero_stride_display_off_set =
          after_zero_stride_display_off_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_zero_stride_display_off_set_library != nullptr &&
          after_zero_stride_display_off_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_zero_stride_display_off_set) {
        std::cerr << "after zero-stride display-off set actual reason="
                  << static_cast<int>(after_zero_stride_display_off_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_zero_stride_display_off_set_library == nullptr
                          ? "<none>"
                          : after_zero_stride_display_off_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_zero_stride_display_off_set,
            "zero-stride display-off SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_zero_stride_display_off_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, 0x09fbfe9cU,
                                "could not read zero-stride display-off top") ==
                    0U &&
                read_guest_word(*memory, main, 0x09fbfea0U,
                                "could not read zero-stride display-off stride") ==
                    0U &&
                read_guest_word(*memory, main, 0x09fbfea4U,
                                "could not read zero-stride display-off format") ==
                    3U,
            "zero-stride display-off GetFrameBuf did not report zero-stride display-off state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_zero_stride_display_off_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_display_off_get_library =
          boundary.library();
      const auto reached_after_zero_stride_display_off_get =
          after_zero_stride_display_off_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_zero_stride_display_off_get_library != nullptr &&
          after_zero_stride_display_off_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cc60U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 3U;
      if (!reached_after_zero_stride_display_off_get) {
        std::cerr << "after zero-stride display-off get actual reason="
                  << static_cast<int>(after_zero_stride_display_off_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_zero_stride_display_off_get_library == nullptr
                          ? "<none>"
                          : after_zero_stride_display_off_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_zero_stride_display_off_get,
            "zero-stride display-off GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_zero_stride_display_off_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_display_off_report_library =
          boundary.library();
      const auto reached_after_zero_stride_display_off_report =
          after_zero_stride_display_off_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_zero_stride_display_off_report_library != nullptr &&
          after_zero_stride_display_off_report_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId;
      if (!reached_after_zero_stride_display_off_report) {
        std::cerr << "after zero-stride display-off report actual reason="
                  << static_cast<int>(
                         after_zero_stride_display_off_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_zero_stride_display_off_report_library == nullptr
                          ? "<none>"
                          : after_zero_stride_display_off_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_zero_stride_display_off_report,
            "zero-stride display-off report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_zero_stride_display_off_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_display_off_terminate_library =
          boundary.library();
      check(after_zero_stride_display_off_terminate.reason ==
                pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_zero_stride_display_off_terminate_library != nullptr &&
                after_zero_stride_display_off_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U,
            "zero-stride display-off TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_zero_stride_display_off_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_zero_stride_display_off_start_library =
          boundary.library();
      const auto reached_after_zero_stride_display_off_start =
          after_zero_stride_display_off_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_zero_stride_display_off_start_library != nullptr &&
          after_zero_stride_display_off_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0U && main.read_gpr(5U) == 0U &&
          main.read_gpr(6U) == 3U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_zero_stride_display_off_start) {
        std::cerr << "after zero-stride display-off StartThread actual reason="
                  << static_cast<int>(
                         after_zero_stride_display_off_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_zero_stride_display_off_start_library == nullptr
                          ? "<none>"
                          : after_zero_stride_display_off_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_zero_stride_display_off_start,
            "zero-stride display-off StartThread did not reach pinned pending display-off SetFrameBuf");
      result = pruntime::service_display_import(
          {after_zero_stride_display_off_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "pending zero-stride display-off SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_zero_stride_display_off_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_zero_stride_display_off_set_library =
          boundary.library();
      const auto reached_after_pending_zero_stride_display_off_set =
          after_pending_zero_stride_display_off_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_zero_stride_display_off_set_library != nullptr &&
          after_pending_zero_stride_display_off_set_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_zero_stride_display_off_set) {
        std::cerr
            << "after pending zero-stride display-off set actual reason="
            << static_cast<int>(
                   after_pending_zero_stride_display_off_set.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_pending_zero_stride_display_off_set_library == nullptr
                    ? "<none>"
                    : after_pending_zero_stride_display_off_set_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_zero_stride_display_off_set,
            "pending zero-stride display-off SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_pending_zero_stride_display_off_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "pending zero-stride display-off GetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_zero_stride_display_off_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_zero_stride_display_off_get_library =
          boundary.library();
      const auto reached_after_pending_zero_stride_display_off_get =
          after_pending_zero_stride_display_off_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_zero_stride_display_off_get_library != nullptr &&
          after_pending_zero_stride_display_off_get_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cc88U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 3U;
      if (!reached_after_pending_zero_stride_display_off_get) {
        std::cerr << "after pending zero-stride display-off get actual reason="
                  << static_cast<int>(
                         after_pending_zero_stride_display_off_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_zero_stride_display_off_get_library ==
                              nullptr
                          ? "<none>"
                          : after_pending_zero_stride_display_off_get_library
                                ->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_zero_stride_display_off_get,
            "pending zero-stride display-off GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_pending_zero_stride_display_off_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_zero_stride_display_off_report_library =
          boundary.library();
      const auto reached_after_pending_zero_stride_display_off_report =
          after_pending_zero_stride_display_off_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_zero_stride_display_off_report_library != nullptr &&
          after_pending_zero_stride_display_off_report_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId;
      if (!reached_after_pending_zero_stride_display_off_report) {
        std::cerr
            << "after pending zero-stride display-off report actual reason="
            << static_cast<int>(
                   after_pending_zero_stride_display_off_report.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_pending_zero_stride_display_off_report_library == nullptr
                    ? "<none>"
                    : after_pending_zero_stride_display_off_report_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_zero_stride_display_off_report,
            "pending zero-stride display-off report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_pending_zero_stride_display_off_terminate =
          scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_zero_stride_display_off_terminate_library =
          boundary.library();
      check(after_pending_zero_stride_display_off_terminate.reason ==
                pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_pending_zero_stride_display_off_terminate_library !=
                    nullptr &&
                after_pending_zero_stride_display_off_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U,
            "pending display-off TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_pending_zero_stride_display_off_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_zero_stride_display_off_start_library =
          boundary.library();
      const auto reached_after_pending_zero_stride_display_off_start =
          after_pending_zero_stride_display_off_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_zero_stride_display_off_start_library != nullptr &&
          after_pending_zero_stride_display_off_start_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088049f8U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_zero_stride_display_off_start) {
        std::cerr << "after pending display-off StartThread actual reason="
                  << static_cast<int>(
                         after_pending_zero_stride_display_off_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_zero_stride_display_off_start_library ==
                              nullptr
                          ? "<none>"
                          : after_pending_zero_stride_display_off_start_library
                                ->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_zero_stride_display_off_start,
            "pending display-off StartThread did not reach pinned pending ABGR SetFrameBuf");
      result = pruntime::service_display_import(
          {after_pending_zero_stride_display_off_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "post-display-off pending ABGR SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_post_display_off_pending_abgr = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_display_off_pending_abgr_library =
          boundary.library();
      const auto reached_after_post_display_off_pending_abgr =
          after_post_display_off_pending_abgr.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_post_display_off_pending_abgr_library != nullptr &&
          after_post_display_off_pending_abgr_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804a18U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_display_off_pending_abgr) {
        std::cerr << "after post-display-off pending ABGR actual reason="
                  << static_cast<int>(
                         after_post_display_off_pending_abgr.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_display_off_pending_abgr_library == nullptr
                          ? "<none>"
                          : after_post_display_off_pending_abgr_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_display_off_pending_abgr,
            "post-display-off pending ABGR did not reach pinned immediate ABGR");
      result = pruntime::service_display_import(
          {after_post_display_off_pending_abgr_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "post-display-off immediate ABGR SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_post_display_off_immediate_abgr = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_display_off_immediate_abgr_library =
          boundary.library();
      const auto reached_after_post_display_off_immediate_abgr =
          after_post_display_off_immediate_abgr.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_post_display_off_immediate_abgr_library != nullptr &&
          after_post_display_off_immediate_abgr_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0U && main.read_gpr(5U) == 0U &&
          main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_display_off_immediate_abgr) {
        std::cerr << "after post-display-off immediate ABGR actual reason="
                  << static_cast<int>(
                         after_post_display_off_immediate_abgr.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_display_off_immediate_abgr_library == nullptr
                          ? "<none>"
                          : after_post_display_off_immediate_abgr_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_display_off_immediate_abgr,
            "post-display-off immediate ABGR did not reach pinned format-zero display-off SetFrameBuf");
      result = pruntime::service_display_import(
          {after_post_display_off_immediate_abgr_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "format-zero display-off SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_format_zero_display_off_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_format_zero_display_off_set_library =
          boundary.library();
      const auto reached_after_format_zero_display_off_set =
          after_format_zero_display_off_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_format_zero_display_off_set_library != nullptr &&
          after_format_zero_display_off_set_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_format_zero_display_off_set) {
        std::cerr << "after format-zero display-off set actual reason="
                  << static_cast<int>(after_format_zero_display_off_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_format_zero_display_off_set_library == nullptr
                          ? "<none>"
                          : after_format_zero_display_off_set_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_format_zero_display_off_set,
            "format-zero display-off SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_format_zero_display_off_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "format-zero display-off GetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_format_zero_display_off_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_format_zero_display_off_get_library =
          boundary.library();
      const auto reached_after_format_zero_display_off_get =
          after_format_zero_display_off_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_format_zero_display_off_get_library != nullptr &&
          after_format_zero_display_off_get_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881ccacU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0U;
      if (!reached_after_format_zero_display_off_get) {
        std::cerr << "after format-zero display-off get actual reason="
                  << static_cast<int>(
                         after_format_zero_display_off_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_format_zero_display_off_get_library == nullptr
                          ? "<none>"
                          : after_format_zero_display_off_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_format_zero_display_off_get,
            "format-zero display-off GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_format_zero_display_off_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_format_zero_display_off_report_library =
          boundary.library();
      const auto reached_after_format_zero_display_off_report =
          after_format_zero_display_off_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_format_zero_display_off_report_library != nullptr &&
          after_format_zero_display_off_report_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId;
      if (!reached_after_format_zero_display_off_report) {
        std::cerr << "after format-zero display-off report actual reason="
                  << static_cast<int>(
                         after_format_zero_display_off_report.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_format_zero_display_off_report_library == nullptr
                          ? "<none>"
                          : after_format_zero_display_off_report_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_format_zero_display_off_report,
            "format-zero display-off report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_format_zero_display_off_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_format_zero_display_off_terminate_library =
          boundary.library();
      check(after_format_zero_display_off_terminate.reason ==
                pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_format_zero_display_off_terminate_library != nullptr &&
                after_format_zero_display_off_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U,
            "format-zero display-off TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_format_zero_display_off_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_format_zero_display_off_start_library =
          boundary.library();
      const auto reached_after_format_zero_display_off_start =
          after_format_zero_display_off_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_format_zero_display_off_start_library != nullptr &&
          after_format_zero_display_off_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == 0U && main.read_gpr(5U) == 0U &&
          main.read_gpr(6U) == 0U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_format_zero_display_off_start) {
        std::cerr << "after format-zero display-off StartThread actual reason="
                  << static_cast<int>(
                         after_format_zero_display_off_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_format_zero_display_off_start_library == nullptr
                          ? "<none>"
                          : after_format_zero_display_off_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_format_zero_display_off_start,
            "format-zero display-off StartThread did not reach pinned pending display-off SetFrameBuf");
      result = pruntime::service_display_import(
          {after_format_zero_display_off_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "pending format-zero display-off SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_format_zero_display_off_set = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_format_zero_display_off_set_library =
          boundary.library();
      const auto reached_after_pending_format_zero_display_off_set =
          after_pending_format_zero_display_off_set.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_format_zero_display_off_set_library != nullptr &&
          after_pending_format_zero_display_off_set_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_format_zero_display_off_set) {
        std::cerr << "after pending format-zero display-off set actual reason="
                  << static_cast<int>(
                         after_pending_format_zero_display_off_set.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_format_zero_display_off_set_library ==
                              nullptr
                          ? "<none>"
                          : after_pending_format_zero_display_off_set_library
                                ->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_format_zero_display_off_set,
            "pending format-zero display-off SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_pending_format_zero_display_off_set_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "pending format-zero display-off GetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_format_zero_display_off_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_format_zero_display_off_get_library =
          boundary.library();
      const auto reached_after_pending_format_zero_display_off_get =
          after_pending_format_zero_display_off_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_format_zero_display_off_get_library != nullptr &&
          after_pending_format_zero_display_off_get_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881ccc4U &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0U;
      if (!reached_after_pending_format_zero_display_off_get) {
        std::cerr << "after pending format-zero display-off get actual reason="
                  << static_cast<int>(
                         after_pending_format_zero_display_off_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_format_zero_display_off_get_library ==
                              nullptr
                          ? "<none>"
                          : after_pending_format_zero_display_off_get_library
                                ->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_format_zero_display_off_get,
            "pending format-zero display-off GetFrameBuf did not reach pinned report time import");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_pending_format_zero_display_off_report = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_format_zero_display_off_report_library =
          boundary.library();
      const auto reached_after_pending_format_zero_display_off_report =
          after_pending_format_zero_display_off_report.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_format_zero_display_off_report_library != nullptr &&
          after_pending_format_zero_display_off_report_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId;
      if (!reached_after_pending_format_zero_display_off_report) {
        std::cerr
            << "after pending format-zero display-off report actual reason="
            << static_cast<int>(
                   after_pending_format_zero_display_off_report.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_pending_format_zero_display_off_report_library == nullptr
                    ? "<none>"
                    : after_pending_format_zero_display_off_report_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_format_zero_display_off_report,
            "pending format-zero display-off report did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_pending_format_zero_display_off_terminate =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_format_zero_display_off_terminate_library =
          boundary.library();
      check(after_pending_format_zero_display_off_terminate.reason ==
                pc::StopReason::InstructionBoundary &&
                !boundary.escaped() &&
                after_pending_format_zero_display_off_terminate_library !=
                    nullptr &&
                after_pending_format_zero_display_off_terminate_library->name ==
                    "ThreadManForUser" &&
                boundary.function_nid() == kThreadManStartThreadNid &&
                main.read_gpr(31U) == 0x08804f78U &&
                main.read_gpr(4U) == kReschedThreadId &&
                main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U,
            "pending format-zero display-off TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_pending_format_zero_display_off_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_format_zero_display_off_start_library =
          boundary.library();
      const auto reached_after_pending_format_zero_display_off_start =
          after_pending_format_zero_display_off_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_pending_format_zero_display_off_start_library != nullptr &&
          after_pending_format_zero_display_off_start_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804a78U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_format_zero_display_off_start) {
        std::cerr
            << "after pending format-zero display-off StartThread actual reason="
            << static_cast<int>(
                   after_pending_format_zero_display_off_start.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_pending_format_zero_display_off_start_library == nullptr
                    ? "<none>"
                    : after_pending_format_zero_display_off_start_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_format_zero_display_off_start,
            "pending format-zero display-off StartThread did not reach pinned pending ABGR SetFrameBuf");
      result = pruntime::service_display_import(
          {after_pending_format_zero_display_off_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late pending ABGR SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_pending_abgr_restore = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_pending_abgr_restore_library = boundary.library();
      const auto reached_after_late_pending_abgr_restore =
          after_late_pending_abgr_restore.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_pending_abgr_restore_library != nullptr &&
          after_late_pending_abgr_restore_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804a98U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_pending_abgr_restore) {
        std::cerr << "after late pending ABGR restore actual reason="
                  << static_cast<int>(after_late_pending_abgr_restore.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_pending_abgr_restore_library == nullptr
                          ? "<none>"
                          : after_late_pending_abgr_restore_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_pending_abgr_restore,
            "late pending ABGR restore did not reach pinned immediate ABGR restore");
      result = pruntime::service_display_import(
          {after_late_pending_abgr_restore_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late immediate ABGR SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_immediate_abgr_restore = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_immediate_abgr_restore_library =
          boundary.library();
      const auto reached_after_late_immediate_abgr_restore =
          after_late_immediate_abgr_restore.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_immediate_abgr_restore_library != nullptr &&
          after_late_immediate_abgr_restore_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayWaitVblankStartNid &&
          main.read_gpr(31U) == 0x08804aa0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_immediate_abgr_restore) {
        std::cerr << "after late immediate ABGR restore actual reason="
                  << static_cast<int>(after_late_immediate_abgr_restore.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_immediate_abgr_restore_library == nullptr
                          ? "<none>"
                          : after_late_immediate_abgr_restore_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_immediate_abgr_restore,
            "late immediate ABGR restore did not reach pinned WaitVblankStart");
      result = pruntime::service_display_import(
          {after_late_immediate_abgr_restore_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "sceDisplayWaitVblankStart should be serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_wait_vblank_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_wait_vblank_start_library = boundary.library();
      const auto reached_after_wait_vblank_start =
          after_wait_vblank_start.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_wait_vblank_start_library != nullptr &&
          after_wait_vblank_start_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x11U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x11U;
      if (!reached_after_wait_vblank_start) {
        std::cerr << "after WaitVblankStart actual reason="
                  << static_cast<int>(after_wait_vblank_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_wait_vblank_start_library == nullptr
                          ? "<none>"
                          : after_wait_vblank_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_wait_vblank_start,
            "WaitVblankStart did not reach pinned transcript write");
      resume_from_import(main, 0x11U);
      const auto after_post_vblank_write = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_write_library = boundary.library();
      const auto reached_after_post_vblank_write =
          after_post_vblank_write.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_write_library != nullptr &&
          after_post_vblank_write_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x46U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x46U;
      if (!reached_after_post_vblank_write) {
        std::cerr << "after post-vblank transcript write actual reason="
                  << static_cast<int>(after_post_vblank_write.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_write_library == nullptr
                          ? "<none>"
                          : after_post_vblank_write_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_write,
            "post-vblank transcript write did not reach pinned next write");
      resume_from_import(main, 0x46U);
      const auto after_post_vblank_write_46 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_write_46_library = boundary.library();
      const auto reached_after_post_vblank_write_46 =
          after_post_vblank_write_46.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_write_46_library != nullptr &&
          after_post_vblank_write_46_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x44U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x44U;
      if (!reached_after_post_vblank_write_46) {
        std::cerr << "after post-vblank transcript write 0x46 actual reason="
                  << static_cast<int>(after_post_vblank_write_46.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_write_46_library == nullptr
                          ? "<none>"
                          : after_post_vblank_write_46_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_write_46,
            "post-vblank transcript write 0x46 did not reach pinned next write");
      resume_from_import(main, 0x44U);
      const auto after_post_vblank_write_44 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_write_44_library = boundary.library();
      const auto reached_after_post_vblank_write_44 =
          after_post_vblank_write_44.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_write_44_library != nullptr &&
          after_post_vblank_write_44_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x57U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x57U;
      if (!reached_after_post_vblank_write_44) {
        std::cerr << "after post-vblank transcript write 0x44 actual reason="
                  << static_cast<int>(after_post_vblank_write_44.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_write_44_library == nullptr
                          ? "<none>"
                          : after_post_vblank_write_44_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_write_44,
            "post-vblank transcript write 0x44 did not reach pinned next write");
      resume_from_import(main, 0x57U);
      const auto after_post_vblank_write_57 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_write_57_library = boundary.library();
      const auto reached_after_post_vblank_write_57 =
          after_post_vblank_write_57.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_write_57_library != nullptr &&
          after_post_vblank_write_57_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x55U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x55U;
      if (!reached_after_post_vblank_write_57) {
        std::cerr << "after post-vblank transcript write 0x57 actual reason="
                  << static_cast<int>(after_post_vblank_write_57.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_write_57_library == nullptr
                          ? "<none>"
                          : after_post_vblank_write_57_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_write_57,
            "post-vblank transcript write 0x57 did not reach pinned next write");
      resume_from_import(main, 0x55U);
      const auto after_post_vblank_write_55 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_write_55_library = boundary.library();
      const auto reached_after_post_vblank_write_55 =
          after_post_vblank_write_55.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_write_55_library != nullptr &&
          after_post_vblank_write_55_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x47U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x47U;
      if (!reached_after_post_vblank_write_55) {
        std::cerr << "after post-vblank transcript write 0x55 actual reason="
                  << static_cast<int>(after_post_vblank_write_55.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_write_55_library == nullptr
                          ? "<none>"
                          : after_post_vblank_write_55_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_write_55,
            "post-vblank transcript write 0x55 did not reach pinned next write");
      resume_from_import(main, 0x47U);
      const auto after_post_vblank_write_47 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_write_47_library = boundary.library();
      const auto reached_after_post_vblank_write_47 =
          after_post_vblank_write_47.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_write_47_library != nullptr &&
          after_post_vblank_write_47_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x45U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x45U;
      if (!reached_after_post_vblank_write_47) {
        std::cerr << "after post-vblank transcript write 0x47 actual reason="
                  << static_cast<int>(after_post_vblank_write_47.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_write_47_library == nullptr
                          ? "<none>"
                          : after_post_vblank_write_47_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_write_47,
            "post-vblank transcript write 0x47 did not reach pinned next write");
      resume_from_import(main, 0x45U);
      const auto after_post_vblank_write_45 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_write_45_library = boundary.library();
      const auto reached_after_post_vblank_write_45 =
          after_post_vblank_write_45.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_write_45_library != nullptr &&
          after_post_vblank_write_45_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x1U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x1U;
      if (!reached_after_post_vblank_write_45) {
        std::cerr << "after post-vblank transcript write 0x45 actual reason="
                  << static_cast<int>(after_post_vblank_write_45.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_write_45_library == nullptr
                          ? "<none>"
                          : after_post_vblank_write_45_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_write_45,
            "post-vblank transcript write 0x45 did not reach pinned next write");
      resume_from_import(main, 0x1U);
      const auto after_post_vblank_write_1 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_write_1_library = boundary.library();
      const auto reached_after_post_vblank_write_1 =
          after_post_vblank_write_1.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_write_1_library != nullptr &&
          after_post_vblank_write_1_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881ccd8U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == kHarnessHeapBase + 0x51U &&
          main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x1U;
      if (!reached_after_post_vblank_write_1) {
        std::cerr << "after post-vblank transcript write 0x1 actual reason="
                  << static_cast<int>(after_post_vblank_write_1.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_write_1_library == nullptr
                          ? "<none>"
                          : after_post_vblank_write_1_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_write_1,
            "post-vblank transcript write 0x1 did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_post_vblank_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_time_library = boundary.library();
      const auto reached_after_post_vblank_time =
          after_post_vblank_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_time_library != nullptr &&
          after_post_vblank_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824658U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_vblank_time) {
        std::cerr << "after post-vblank time actual reason="
                  << static_cast<int>(after_post_vblank_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_time_library == nullptr
                          ? "<none>"
                          : after_post_vblank_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_time,
            "post-vblank time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_post_vblank_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_terminate_library = boundary.library();
      const auto reached_after_post_vblank_terminate =
          after_post_vblank_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_post_vblank_terminate_library != nullptr &&
          after_post_vblank_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x08824677U &&
          main.read_gpr(8U) == 0x0881ccf4U &&
          main.read_gpr(9U) == 0x08824674U;
      if (!reached_after_post_vblank_terminate) {
        std::cerr << "after post-vblank TerminateThread actual reason="
                  << static_cast<int>(after_post_vblank_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_terminate_library == nullptr
                          ? "<none>"
                          : after_post_vblank_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_terminate,
            "post-vblank TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_post_vblank_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_start_library = boundary.library();
      const auto reached_after_post_vblank_start =
          after_post_vblank_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_start_library != nullptr &&
          after_post_vblank_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x088043c4U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x08824674U;
      if (!reached_after_post_vblank_start) {
        std::cerr << "after post-vblank StartThread actual reason="
                  << static_cast<int>(after_post_vblank_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_start_library == nullptr
                          ? "<none>"
                          : after_post_vblank_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_start,
            "post-vblank StartThread did not reach pinned GetFrameBuf");
      const auto after_post_vblank_top_pointer = main.read_gpr(4U);
      const auto after_post_vblank_stride_pointer = main.read_gpr(5U);
      const auto after_post_vblank_format_pointer = main.read_gpr(6U);
      auto after_post_vblank_get_result = pruntime::service_display_import(
          {after_post_vblank_start_library->name, boundary.function_nid()},
          main, *memory, display);
      check(after_post_vblank_get_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, after_post_vblank_top_pointer,
                                "could not read post-vblank GetFrameBuf top") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(
                    *memory, main, after_post_vblank_stride_pointer,
                    "could not read post-vblank GetFrameBuf stride") == 512U &&
                read_guest_word(
                    *memory, main, after_post_vblank_format_pointer,
                    "could not read post-vblank GetFrameBuf format") == 3U,
            "post-vblank sceDisplayGetFrameBuf(sync=1) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_post_vblank_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_vblank_get_library = boundary.library();
      const auto reached_after_post_vblank_get =
          after_post_vblank_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_vblank_get_library != nullptr &&
          after_post_vblank_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9d0U &&
          main.read_gpr(5U) == 0x0881ccf8U &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x08824674U;
      if (!reached_after_post_vblank_get) {
        std::cerr << "after post-vblank GetFrameBuf actual reason="
                  << static_cast<int>(after_post_vblank_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_vblank_get_library == nullptr
                          ? "<none>"
                          : after_post_vblank_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_vblank_get,
            "post-vblank GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_post_get_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_get_time_library = boundary.library();
      const auto reached_after_post_get_time =
          after_post_get_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_get_time_library != nullptr &&
          after_post_get_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x0882467cU &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_get_time) {
        std::cerr << "after post-GetFrameBuf time actual reason="
                  << static_cast<int>(after_post_get_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_get_time_library == nullptr
                          ? "<none>"
                          : after_post_get_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_get_time,
            "post-GetFrameBuf time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_post_get_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_get_terminate_library = boundary.library();
      const auto reached_after_post_get_terminate =
          after_post_get_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_post_get_terminate_library != nullptr &&
          after_post_get_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x088246b4U &&
          main.read_gpr(8U) == 0x0881c9f6U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_get_terminate) {
        std::cerr << "after post-GetFrameBuf TerminateThread actual reason="
                  << static_cast<int>(after_post_get_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_get_terminate_library == nullptr
                          ? "<none>"
                          : after_post_get_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_get_terminate,
            "post-GetFrameBuf TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_post_get_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_get_start_library = boundary.library();
      const auto reached_after_post_get_start =
          after_post_get_start.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_get_start_library != nullptr &&
          after_post_get_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804408U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_get_start) {
        std::cerr << "after post-GetFrameBuf StartThread actual reason="
                  << static_cast<int>(after_post_get_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_get_start_library == nullptr
                          ? "<none>"
                          : after_post_get_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_get_start,
            "post-GetFrameBuf StartThread did not reach pinned GetFrameBuf");
      const auto after_post_get_sync0_top_pointer = main.read_gpr(4U);
      const auto after_post_get_sync0_stride_pointer = main.read_gpr(5U);
      const auto after_post_get_sync0_format_pointer = main.read_gpr(6U);
      auto after_post_get_sync0_result = pruntime::service_display_import(
          {after_post_get_start_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(after_post_get_sync0_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main,
                                after_post_get_sync0_top_pointer,
                                "could not read post-GetFrameBuf sync0 top") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(
                    *memory, main, after_post_get_sync0_stride_pointer,
                    "could not read post-GetFrameBuf sync0 stride") == 512U &&
                read_guest_word(
                    *memory, main, after_post_get_sync0_format_pointer,
                    "could not read post-GetFrameBuf sync0 format") == 3U,
            "post-GetFrameBuf sceDisplayGetFrameBuf(sync=0) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_post_get_sync0 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_get_sync0_library = boundary.library();
      const auto reached_after_post_get_sync0 =
          after_post_get_sync0.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_get_sync0_library != nullptr &&
          after_post_get_sync0_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9fcU &&
          main.read_gpr(5U) == 0x0881ccf8U &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_get_sync0) {
        std::cerr << "after post-GetFrameBuf sync0 actual reason="
                  << static_cast<int>(after_post_get_sync0.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_get_sync0_library == nullptr
                          ? "<none>"
                          : after_post_get_sync0_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_get_sync0,
            "post-GetFrameBuf sync0 did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_post_sync0_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_sync0_time_library = boundary.library();
      const auto reached_after_post_sync0_time =
          after_post_sync0_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_sync0_time_library != nullptr &&
          after_post_sync0_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x088246b9U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_sync0_time) {
        std::cerr << "after post-sync0 time actual reason="
                  << static_cast<int>(after_post_sync0_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_sync0_time_library == nullptr
                          ? "<none>"
                          : after_post_sync0_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_sync0_time,
            "post-sync0 time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_post_sync0_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_sync0_terminate_library = boundary.library();
      const auto reached_after_post_sync0_terminate =
          after_post_sync0_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_post_sync0_terminate_library != nullptr &&
          after_post_sync0_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x088246f3U &&
          main.read_gpr(8U) == 0x0881ca24U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_sync0_terminate) {
        std::cerr << "after post-sync0 TerminateThread actual reason="
                  << static_cast<int>(after_post_sync0_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_sync0_terminate_library == nullptr
                          ? "<none>"
                          : after_post_sync0_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_sync0_terminate,
            "post-sync0 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_post_sync0_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_post_sync0_start_library = boundary.library();
      const auto reached_after_post_sync0_start =
          after_post_sync0_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_post_sync0_start_library != nullptr &&
          after_post_sync0_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 256U && main.read_gpr(6U) == 1U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 1U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_post_sync0_start) {
        std::cerr << "after post-sync0 StartThread actual reason="
                  << static_cast<int>(after_post_sync0_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_post_sync0_start_library == nullptr
                          ? "<none>"
                          : after_post_sync0_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_post_sync0_start,
            "post-sync0 StartThread did not reach pinned SetFrameBuf");
      auto pending_rgb5551_result = pruntime::service_display_import(
          {after_post_sync0_start_library->name, boundary.function_nid()}, main,
          *memory, display);
      const auto preserved_after_pending_rgb5551 =
          display.guest_framebuffer_state(
              pdisplay::DisplaySetBufferSync::NextFrame);
      check(pending_rgb5551_result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSize,
            "pending narrow RGB5551 SetFrameBuf did not reject as invalid size");
      check(preserved_after_pending_rgb5551.status ==
                    pdisplay::DisplayControllerStatus::Ok &&
                preserved_after_pending_rgb5551.state.has_value() &&
                !preserved_after_pending_rgb5551.state->display_off &&
                preserved_after_pending_rgb5551.state->framebuffer_address ==
                    pmem::kVramPhysicalBase &&
                preserved_after_pending_rgb5551.state->stride_pixels == 512U &&
                preserved_after_pending_rgb5551.state->pixel_format ==
                    pdisplay::PixelFormat::Abgr8888,
            "pending narrow RGB5551 SetFrameBuf changed visible query state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_pending_rgb5551 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_pending_rgb5551_library = boundary.library();
      const auto reached_after_pending_rgb5551 =
          after_pending_rgb5551.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_pending_rgb5551_library != nullptr &&
          after_pending_rgb5551_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_pending_rgb5551) {
        std::cerr << "after pending RGB5551 SetFrameBuf actual reason="
                  << static_cast<int>(after_pending_rgb5551.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_pending_rgb5551_library == nullptr
                          ? "<none>"
                          : after_pending_rgb5551_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_pending_rgb5551,
            "pending RGB5551 SetFrameBuf did not reach pinned GetFrameBuf");
      const auto after_rgb5551_rejection_top_pointer = main.read_gpr(4U);
      const auto after_rgb5551_rejection_stride_pointer = main.read_gpr(5U);
      const auto after_rgb5551_rejection_format_pointer = main.read_gpr(6U);
      auto after_rgb5551_rejection_get_result =
          pruntime::service_display_import(
              {after_pending_rgb5551_library->name, boundary.function_nid()},
              main, *memory, display);
      check(after_rgb5551_rejection_get_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(
                    *memory, main, after_rgb5551_rejection_top_pointer,
                    "could not read after-RGB5551 GetFrameBuf top") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(
                    *memory, main, after_rgb5551_rejection_stride_pointer,
                    "could not read after-RGB5551 GetFrameBuf stride") == 512U &&
                read_guest_word(
                    *memory, main, after_rgb5551_rejection_format_pointer,
                    "could not read after-RGB5551 GetFrameBuf format") == 3U,
            "post-RGB5551-rejection GetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_rgb5551_rejection_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_rejection_get_library = boundary.library();
      const auto reached_after_rgb5551_rejection_get =
          after_rgb5551_rejection_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_rgb5551_rejection_get_library != nullptr &&
          after_rgb5551_rejection_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881cd08U &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSize &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_rgb5551_rejection_get) {
        std::cerr << "after RGB5551 rejection GetFrameBuf actual reason="
                  << static_cast<int>(after_rgb5551_rejection_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_rejection_get_library == nullptr
                          ? "<none>"
                          : after_rgb5551_rejection_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_rejection_get,
            "RGB5551 rejection GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_rgb5551_rejection_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_rejection_time_library = boundary.library();
      const auto reached_after_rgb5551_rejection_time =
          after_rgb5551_rejection_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_rgb5551_rejection_time_library != nullptr &&
          after_rgb5551_rejection_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x088246f8U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_rejection_time) {
        std::cerr << "after RGB5551 rejection time actual reason="
                  << static_cast<int>(after_rgb5551_rejection_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_rejection_time_library == nullptr
                          ? "<none>"
                          : after_rgb5551_rejection_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_rejection_time,
            "RGB5551 rejection time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_rgb5551_rejection_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_rejection_terminate_library =
          boundary.library();
      const auto reached_after_rgb5551_rejection_terminate =
          after_rgb5551_rejection_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_rgb5551_rejection_terminate_library != nullptr &&
          after_rgb5551_rejection_terminate_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x0882474bU &&
          main.read_gpr(8U) == 0x0881c99fU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_rejection_terminate) {
        std::cerr << "after RGB5551 rejection TerminateThread actual reason="
                  << static_cast<int>(
                         after_rgb5551_rejection_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_rejection_terminate_library == nullptr
                          ? "<none>"
                          : after_rgb5551_rejection_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_rejection_terminate,
            "RGB5551 rejection TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_rgb5551_rejection_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_rejection_start_library = boundary.library();
      const auto reached_after_rgb5551_rejection_start =
          after_rgb5551_rejection_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_rgb5551_rejection_start_library != nullptr &&
          after_rgb5551_rejection_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x088043c4U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_rejection_start) {
        std::cerr << "after RGB5551 rejection StartThread actual reason="
                  << static_cast<int>(after_rgb5551_rejection_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_rejection_start_library == nullptr
                          ? "<none>"
                          : after_rgb5551_rejection_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_rejection_start,
            "RGB5551 rejection StartThread did not reach pinned GetFrameBuf");
      const auto after_rgb5551_cycle_top_pointer = main.read_gpr(4U);
      const auto after_rgb5551_cycle_stride_pointer = main.read_gpr(5U);
      const auto after_rgb5551_cycle_format_pointer = main.read_gpr(6U);
      auto after_rgb5551_cycle_get_result = pruntime::service_display_import(
          {after_rgb5551_rejection_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(after_rgb5551_cycle_get_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(
                    *memory, main, after_rgb5551_cycle_top_pointer,
                    "could not read after-RGB5551-cycle GetFrameBuf top") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(
                    *memory, main, after_rgb5551_cycle_stride_pointer,
                    "could not read after-RGB5551-cycle GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, after_rgb5551_cycle_format_pointer,
                    "could not read after-RGB5551-cycle GetFrameBuf format") ==
                    3U,
            "post-RGB5551-rejection-cycle GetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_rgb5551_cycle_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_cycle_get_library = boundary.library();
      const auto reached_after_rgb5551_cycle_get =
          after_rgb5551_cycle_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_rgb5551_cycle_get_library != nullptr &&
          after_rgb5551_cycle_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9d0U &&
          main.read_gpr(5U) == 0x0881cd2cU &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_cycle_get) {
        std::cerr << "after RGB5551 cycle GetFrameBuf actual reason="
                  << static_cast<int>(after_rgb5551_cycle_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_cycle_get_library == nullptr
                          ? "<none>"
                          : after_rgb5551_cycle_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_cycle_get,
            "RGB5551 cycle GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_rgb5551_cycle_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_cycle_time_library = boundary.library();
      const auto reached_after_rgb5551_cycle_time =
          after_rgb5551_cycle_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_rgb5551_cycle_time_library != nullptr &&
          after_rgb5551_cycle_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824750U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_cycle_time) {
        std::cerr << "after RGB5551 cycle time actual reason="
                  << static_cast<int>(after_rgb5551_cycle_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_cycle_time_library == nullptr
                          ? "<none>"
                          : after_rgb5551_cycle_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_cycle_time,
            "RGB5551 cycle time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_rgb5551_cycle_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_cycle_terminate_library = boundary.library();
      const auto reached_after_rgb5551_cycle_terminate =
          after_rgb5551_cycle_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_rgb5551_cycle_terminate_library != nullptr &&
          after_rgb5551_cycle_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x08824787U &&
          main.read_gpr(8U) == 0x0881c9f6U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_cycle_terminate) {
        std::cerr << "after RGB5551 cycle TerminateThread actual reason="
                  << static_cast<int>(after_rgb5551_cycle_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_cycle_terminate_library == nullptr
                          ? "<none>"
                          : after_rgb5551_cycle_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_cycle_terminate,
            "RGB5551 cycle TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_rgb5551_cycle_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_cycle_start_library = boundary.library();
      const auto reached_after_rgb5551_cycle_start =
          after_rgb5551_cycle_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_rgb5551_cycle_start_library != nullptr &&
          after_rgb5551_cycle_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804408U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_cycle_start) {
        std::cerr << "after RGB5551 cycle StartThread actual reason="
                  << static_cast<int>(after_rgb5551_cycle_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_cycle_start_library == nullptr
                          ? "<none>"
                          : after_rgb5551_cycle_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_cycle_start,
            "RGB5551 cycle StartThread did not reach pinned GetFrameBuf");
      const auto after_rgb5551_cycle_sync0_top_pointer = main.read_gpr(4U);
      const auto after_rgb5551_cycle_sync0_stride_pointer = main.read_gpr(5U);
      const auto after_rgb5551_cycle_sync0_format_pointer = main.read_gpr(6U);
      auto after_rgb5551_cycle_sync0_result = pruntime::service_display_import(
          {after_rgb5551_cycle_start_library->name, boundary.function_nid()},
          main, *memory, display);
      check(after_rgb5551_cycle_sync0_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(
                    *memory, main, after_rgb5551_cycle_sync0_top_pointer,
                    "could not read RGB5551-cycle sync0 GetFrameBuf top") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(
                    *memory, main, after_rgb5551_cycle_sync0_stride_pointer,
                    "could not read RGB5551-cycle sync0 GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, after_rgb5551_cycle_sync0_format_pointer,
                    "could not read RGB5551-cycle sync0 GetFrameBuf format") ==
                    3U,
            "RGB5551-cycle GetFrameBuf(sync=0) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_rgb5551_cycle_sync0 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_cycle_sync0_library = boundary.library();
      const auto reached_after_rgb5551_cycle_sync0 =
          after_rgb5551_cycle_sync0.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_rgb5551_cycle_sync0_library != nullptr &&
          after_rgb5551_cycle_sync0_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9fcU &&
          main.read_gpr(5U) == 0x0881cd2cU &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_cycle_sync0) {
        std::cerr << "after RGB5551 cycle sync0 actual reason="
                  << static_cast<int>(after_rgb5551_cycle_sync0.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_cycle_sync0_library == nullptr
                          ? "<none>"
                          : after_rgb5551_cycle_sync0_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_cycle_sync0,
            "RGB5551-cycle sync0 GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_rgb5551_cycle_sync0_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_cycle_sync0_time_library = boundary.library();
      const auto reached_after_rgb5551_cycle_sync0_time =
          after_rgb5551_cycle_sync0_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_rgb5551_cycle_sync0_time_library != nullptr &&
          after_rgb5551_cycle_sync0_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x0882478cU &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_cycle_sync0_time) {
        std::cerr << "after RGB5551-cycle sync0 time actual reason="
                  << static_cast<int>(after_rgb5551_cycle_sync0_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_cycle_sync0_time_library == nullptr
                          ? "<none>"
                          : after_rgb5551_cycle_sync0_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_cycle_sync0_time,
            "RGB5551-cycle sync0 time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_rgb5551_cycle_sync0_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_cycle_sync0_terminate_library =
          boundary.library();
      const auto reached_after_rgb5551_cycle_sync0_terminate =
          after_rgb5551_cycle_sync0_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_rgb5551_cycle_sync0_terminate_library != nullptr &&
          after_rgb5551_cycle_sync0_terminate_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x088247c5U &&
          main.read_gpr(8U) == 0x0881ca24U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_cycle_sync0_terminate) {
        std::cerr << "after RGB5551-cycle sync0 TerminateThread actual reason="
                  << static_cast<int>(
                         after_rgb5551_cycle_sync0_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_cycle_sync0_terminate_library == nullptr
                          ? "<none>"
                          : after_rgb5551_cycle_sync0_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_cycle_sync0_terminate,
            "RGB5551-cycle sync0 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_rgb5551_cycle_sync0_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_rgb5551_cycle_sync0_start_library = boundary.library();
      const auto reached_after_rgb5551_cycle_sync0_start =
          after_rgb5551_cycle_sync0_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_rgb5551_cycle_sync0_start_library != nullptr &&
          after_rgb5551_cycle_sync0_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804b18U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_rgb5551_cycle_sync0_start) {
        std::cerr << "after RGB5551-cycle sync0 StartThread actual reason="
                  << static_cast<int>(after_rgb5551_cycle_sync0_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_rgb5551_cycle_sync0_start_library == nullptr
                          ? "<none>"
                          : after_rgb5551_cycle_sync0_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_rgb5551_cycle_sync0_start,
            "RGB5551-cycle sync0 StartThread did not reach pinned SetFrameBuf");
      auto late_pending_abgr_result = pruntime::service_display_import(
          {after_rgb5551_cycle_sync0_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      const auto late_pending_abgr_query =
          display.guest_framebuffer_state(
              pdisplay::DisplaySetBufferSync::NextFrame);
      check(late_pending_abgr_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                late_pending_abgr_query.status ==
                    pdisplay::DisplayControllerStatus::Ok &&
                late_pending_abgr_query.state.has_value() &&
                !late_pending_abgr_query.state->display_off &&
                late_pending_abgr_query.state->framebuffer_address ==
                    pmem::kVramPhysicalBase &&
                late_pending_abgr_query.state->stride_pixels == 512U &&
                late_pending_abgr_query.state->pixel_format ==
                    pdisplay::PixelFormat::Abgr8888,
            "late pending ABGR8888 SetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_final_pending_abgr = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_final_pending_abgr_library = boundary.library();
      const auto reached_after_final_pending_abgr =
          after_final_pending_abgr.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_final_pending_abgr_library != nullptr &&
          after_final_pending_abgr_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804b38U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_final_pending_abgr) {
        std::cerr << "after late pending ABGR SetFrameBuf actual reason="
                  << static_cast<int>(after_final_pending_abgr.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_final_pending_abgr_library == nullptr
                          ? "<none>"
                          : after_final_pending_abgr_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_final_pending_abgr,
            "late pending ABGR SetFrameBuf did not reach pinned immediate SetFrameBuf");
      auto late_immediate_abgr_result = pruntime::service_display_import(
          {after_final_pending_abgr_library->name, boundary.function_nid()},
          main, *memory, display);
      const auto late_immediate_abgr_query =
          display.guest_framebuffer_state(
              pdisplay::DisplaySetBufferSync::Immediate);
      check(late_immediate_abgr_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                late_immediate_abgr_query.status ==
                    pdisplay::DisplayControllerStatus::Ok &&
                late_immediate_abgr_query.state.has_value() &&
                !late_immediate_abgr_query.state->display_off &&
                late_immediate_abgr_query.state->framebuffer_address ==
                    pmem::kVramPhysicalBase &&
                late_immediate_abgr_query.state->stride_pixels == 512U &&
                late_immediate_abgr_query.state->pixel_format ==
                    pdisplay::PixelFormat::Abgr8888,
            "late immediate ABGR8888 SetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_final_immediate_abgr = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_final_immediate_abgr_library = boundary.library();
      const auto reached_after_final_immediate_abgr =
          after_final_immediate_abgr.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_final_immediate_abgr_library != nullptr &&
          after_final_immediate_abgr_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayWaitVblankStartNid &&
          main.read_gpr(31U) == 0x08804b40U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_final_immediate_abgr) {
        std::cerr << "after late immediate ABGR SetFrameBuf actual reason="
                  << static_cast<int>(after_final_immediate_abgr.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_final_immediate_abgr_library == nullptr
                          ? "<none>"
                          : after_final_immediate_abgr_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_final_immediate_abgr,
            "late immediate ABGR SetFrameBuf did not reach pinned WaitVblankStart");
      auto late_wait_result = pruntime::service_display_import(
          {after_final_immediate_abgr_library->name, boundary.function_nid()},
          main, *memory, display);
      check(late_wait_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late sceDisplayWaitVblankStart was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_wait = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_wait_library = boundary.library();
      const auto reached_after_late_wait =
          after_late_wait.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_wait_library != nullptr &&
          after_late_wait_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x24U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x24U;
      if (!reached_after_late_wait) {
        std::cerr << "after late WaitVblankStart actual reason="
                  << static_cast<int>(after_late_wait.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_wait_library == nullptr
                          ? "<none>"
                          : after_late_wait_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_wait,
            "late WaitVblankStart did not reach pinned transcript write");
      resume_from_import(main, 0x24U);
      const auto after_late_write_24 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_write_24_library = boundary.library();
      const auto reached_after_late_write_24 =
          after_late_write_24.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_write_24_library != nullptr &&
          after_late_write_24_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x3dU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x3dU;
      if (!reached_after_late_write_24) {
        std::cerr << "after late transcript write 0x24 actual reason="
                  << static_cast<int>(after_late_write_24.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_write_24_library == nullptr
                          ? "<none>"
                          : after_late_write_24_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_write_24,
            "late transcript write 0x24 did not reach pinned next write");
      resume_from_import(main, 0x3dU);
      const auto after_late_write_3d = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_write_3d_library = boundary.library();
      const auto reached_after_late_write_3d =
          after_late_write_3d.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_write_3d_library != nullptr &&
          after_late_write_3d_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x3fU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x3fU;
      if (!reached_after_late_write_3d) {
        std::cerr << "after late transcript write 0x3d actual reason="
                  << static_cast<int>(after_late_write_3d.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_write_3d_library == nullptr
                          ? "<none>"
                          : after_late_write_3d_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_write_3d,
            "late transcript write 0x3d did not reach pinned next write");
      resume_from_import(main, 0x3fU);
      const auto after_late_write_3f = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_write_3f_library = boundary.library();
      const auto reached_after_late_write_3f =
          after_late_write_3f.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_write_3f_library != nullptr &&
          after_late_write_3f_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x58U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x58U;
      if (!reached_after_late_write_3f) {
        std::cerr << "after late transcript write 0x3f actual reason="
                  << static_cast<int>(after_late_write_3f.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_write_3f_library == nullptr
                          ? "<none>"
                          : after_late_write_3f_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_write_3f,
            "late transcript write 0x3f did not reach pinned next write");
      resume_from_import(main, 0x58U);
      const auto after_late_write_58 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_write_58_library = boundary.library();
      const auto reached_after_late_write_58 =
          after_late_write_58.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_write_58_library != nullptr &&
          after_late_write_58_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x3cU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x3cU;
      if (!reached_after_late_write_58) {
        std::cerr << "after late transcript write 0x58 actual reason="
                  << static_cast<int>(after_late_write_58.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_write_58_library == nullptr
                          ? "<none>"
                          : after_late_write_58_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_write_58,
            "late transcript write 0x58 did not reach pinned next write");
      resume_from_import(main, 0x3cU);
      const auto after_late_write_3c = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_write_3c_library = boundary.library();
      const auto reached_after_late_write_3c =
          after_late_write_3c.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_write_3c_library != nullptr &&
          after_late_write_3c_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x3eU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x3eU;
      if (!reached_after_late_write_3c) {
        std::cerr << "after late transcript write 0x3c actual reason="
                  << static_cast<int>(after_late_write_3c.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_write_3c_library == nullptr
                          ? "<none>"
                          : after_late_write_3c_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_write_3c,
            "late transcript write 0x3c did not reach pinned next write");
      resume_from_import(main, 0x3eU);
      const auto after_late_write_3e = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_write_3e_library = boundary.library();
      const auto reached_after_late_write_3e =
          after_late_write_3e.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_write_3e_library != nullptr &&
          after_late_write_3e_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 1U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 1U;
      if (!reached_after_late_write_3e) {
        std::cerr << "after late transcript write 0x3e actual reason="
                  << static_cast<int>(after_late_write_3e.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_write_3e_library == nullptr
                          ? "<none>"
                          : after_late_write_3e_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_write_3e,
            "late transcript write 0x3e did not reach pinned next write");
      resume_from_import(main, 1U);
      const auto after_late_write_1 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_write_1_library = boundary.library();
      const auto reached_after_late_write_1 =
          after_late_write_1.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_write_1_library != nullptr &&
          after_late_write_1_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881cd3cU &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == kHarnessHeapBase + 0x51U &&
          main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 1U;
      if (!reached_after_late_write_1) {
        std::cerr << "after late transcript write 0x1 actual reason="
                  << static_cast<int>(after_late_write_1.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_write_1_library == nullptr
                          ? "<none>"
                          : after_late_write_1_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_write_1,
            "late transcript write 0x1 did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_time_library = boundary.library();
      const auto reached_after_late_time =
          after_late_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_time_library != nullptr &&
          after_late_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824658U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_time) {
        std::cerr << "after late time query actual reason="
                  << static_cast<int>(after_late_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_time_library == nullptr
                          ? "<none>"
                          : after_late_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_time,
            "late time query did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_terminate_library = boundary.library();
      const auto reached_after_late_terminate =
          after_late_terminate.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_terminate_library != nullptr &&
          after_late_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x08824671U &&
          main.read_gpr(8U) == 0x0881cd54U && main.read_gpr(9U) == 0x08824670U;
      if (!reached_after_late_terminate) {
        std::cerr << "after late TerminateThread actual reason="
                  << static_cast<int>(after_late_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_terminate_library == nullptr
                          ? "<none>"
                          : after_late_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_terminate,
            "late TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_start_library = boundary.library();
      const auto reached_after_late_start =
          after_late_start.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_start_library != nullptr &&
          after_late_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x088043c4U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x08824670U;
      if (!reached_after_late_start) {
        std::cerr << "after late StartThread actual reason="
                  << static_cast<int>(after_late_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_start_library == nullptr
                          ? "<none>"
                          : after_late_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_start,
            "late StartThread did not reach pinned GetFrameBuf");
      const auto late_get_top_pointer = main.read_gpr(4U);
      const auto late_get_stride_pointer = main.read_gpr(5U);
      const auto late_get_format_pointer = main.read_gpr(6U);
      auto late_get_result = pruntime::service_display_import(
          {after_late_start_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(late_get_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, late_get_top_pointer,
                                "could not read late GetFrameBuf top") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(*memory, main, late_get_stride_pointer,
                                "could not read late GetFrameBuf stride") ==
                    512U &&
                read_guest_word(*memory, main, late_get_format_pointer,
                                "could not read late GetFrameBuf format") == 3U,
            "late sceDisplayGetFrameBuf(sync=1) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_get_library = boundary.library();
      const auto reached_after_late_get =
          after_late_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_get_library != nullptr &&
          after_late_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9d0U &&
          main.read_gpr(5U) == 0x0881ccf8U &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x08824670U;
      if (!reached_after_late_get) {
        std::cerr << "after late GetFrameBuf actual reason="
                  << static_cast<int>(after_late_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_get_library == nullptr
                          ? "<none>"
                          : after_late_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_get,
            "late GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_get_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_get_time_library = boundary.library();
      const auto reached_after_late_get_time =
          after_late_get_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_get_time_library != nullptr &&
          after_late_get_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824676U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_get_time) {
        std::cerr << "after late GetFrameBuf time actual reason="
                  << static_cast<int>(after_late_get_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_get_time_library == nullptr
                          ? "<none>"
                          : after_late_get_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_get_time,
            "late GetFrameBuf time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_get_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_get_terminate_library = boundary.library();
      const auto reached_after_late_get_terminate =
          after_late_get_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_get_terminate_library != nullptr &&
          after_late_get_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x088246aeU &&
          main.read_gpr(8U) == 0x0881c9f6U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_get_terminate) {
        std::cerr << "after late GetFrameBuf TerminateThread actual reason="
                  << static_cast<int>(after_late_get_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_get_terminate_library == nullptr
                          ? "<none>"
                          : after_late_get_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_get_terminate,
            "late GetFrameBuf TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_get_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_get_start_library = boundary.library();
      const auto reached_after_late_get_start =
          after_late_get_start.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_get_start_library != nullptr &&
          after_late_get_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804408U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_get_start) {
        std::cerr << "after late GetFrameBuf StartThread actual reason="
                  << static_cast<int>(after_late_get_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_get_start_library == nullptr
                          ? "<none>"
                          : after_late_get_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_get_start,
            "late GetFrameBuf StartThread did not reach pinned GetFrameBuf");
      const auto late_get_sync0_top_pointer = main.read_gpr(4U);
      const auto late_get_sync0_stride_pointer = main.read_gpr(5U);
      const auto late_get_sync0_format_pointer = main.read_gpr(6U);
      auto late_get_sync0_result = pruntime::service_display_import(
          {after_late_get_start_library->name, boundary.function_nid()}, main,
          *memory, display);
      check(late_get_sync0_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, late_get_sync0_top_pointer,
                                "could not read late sync0 GetFrameBuf top") ==
                    pmem::kVramPhysicalBase &&
                read_guest_word(
                    *memory, main, late_get_sync0_stride_pointer,
                    "could not read late sync0 GetFrameBuf stride") == 512U &&
                read_guest_word(*memory, main, late_get_sync0_format_pointer,
                                "could not read late sync0 GetFrameBuf format") ==
                    3U,
            "late sceDisplayGetFrameBuf(sync=0) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_get_sync0 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_get_sync0_library = boundary.library();
      const auto reached_after_late_get_sync0 =
          after_late_get_sync0.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_get_sync0_library != nullptr &&
          after_late_get_sync0_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9fcU &&
          main.read_gpr(5U) == 0x0881ccf8U &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_get_sync0) {
        std::cerr << "after late GetFrameBuf sync0 actual reason="
                  << static_cast<int>(after_late_get_sync0.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_get_sync0_library == nullptr
                          ? "<none>"
                          : after_late_get_sync0_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_get_sync0,
            "late GetFrameBuf sync0 did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_sync0_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_sync0_time_library = boundary.library();
      const auto reached_after_late_sync0_time =
          after_late_sync0_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_sync0_time_library != nullptr &&
          after_late_sync0_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x088246b3U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_sync0_time) {
        std::cerr << "after late sync0 time actual reason="
                  << static_cast<int>(after_late_sync0_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_sync0_time_library == nullptr
                          ? "<none>"
                          : after_late_sync0_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_sync0_time,
            "late sync0 time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_sync0_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_sync0_terminate_library = boundary.library();
      const auto reached_after_late_sync0_terminate =
          after_late_sync0_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_sync0_terminate_library != nullptr &&
          after_late_sync0_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x088246edU &&
          main.read_gpr(8U) == 0x0881ca24U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_sync0_terminate) {
        std::cerr << "after late sync0 TerminateThread actual reason="
                  << static_cast<int>(after_late_sync0_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_sync0_terminate_library == nullptr
                          ? "<none>"
                          : after_late_sync0_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_sync0_terminate,
            "late sync0 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_sync0_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_sync0_start_library = boundary.library();
      const auto reached_after_late_sync0_start =
          after_late_sync0_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_sync0_start_library != nullptr &&
          after_late_sync0_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase + 0x88000U &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_sync0_start) {
        std::cerr << "after late sync0 StartThread actual reason="
                  << static_cast<int>(after_late_sync0_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_sync0_start_library == nullptr
                          ? "<none>"
                          : after_late_sync0_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_sync0_start,
            "late sync0 StartThread did not reach pinned offset SetFrameBuf");
      auto late_pending_offset_result = pruntime::service_display_import(
          {after_late_sync0_start_library->name, boundary.function_nid()},
          main, *memory, display);
      const auto late_pending_offset_query =
          display.guest_framebuffer_state(
              pdisplay::DisplaySetBufferSync::NextFrame);
      check(late_pending_offset_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                late_pending_offset_query.status ==
                    pdisplay::DisplayControllerStatus::Ok &&
                late_pending_offset_query.state.has_value() &&
                !late_pending_offset_query.state->display_off &&
                late_pending_offset_query.state->framebuffer_address ==
                    pmem::kVramPhysicalBase + 0x88000U &&
                late_pending_offset_query.state->stride_pixels == 512U &&
                late_pending_offset_query.state->pixel_format ==
                    pdisplay::PixelFormat::Abgr8888,
            "late pending offset ABGR8888 SetFrameBuf was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_pending_offset = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_pending_offset_library = boundary.library();
      const auto reached_after_late_pending_offset =
          after_late_pending_offset.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_pending_offset_library != nullptr &&
          after_late_pending_offset_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 1U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_pending_offset) {
        std::cerr << "after late pending offset SetFrameBuf actual reason="
                  << static_cast<int>(after_late_pending_offset.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_pending_offset_library == nullptr
                          ? "<none>"
                          : after_late_pending_offset_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_pending_offset,
            "late pending offset SetFrameBuf did not reach pinned GetFrameBuf");
      const auto late_offset_get_top_pointer = main.read_gpr(4U);
      const auto late_offset_get_stride_pointer = main.read_gpr(5U);
      const auto late_offset_get_format_pointer = main.read_gpr(6U);
      auto late_offset_get_result = pruntime::service_display_import(
          {after_late_pending_offset_library->name, boundary.function_nid()},
          main, *memory, display);
      check(late_offset_get_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(*memory, main, late_offset_get_top_pointer,
                                "could not read late offset GetFrameBuf top") ==
                    pmem::kVramPhysicalBase + 0x88000U &&
                read_guest_word(*memory, main, late_offset_get_stride_pointer,
                                "could not read late offset GetFrameBuf stride") ==
                    512U &&
                read_guest_word(*memory, main, late_offset_get_format_pointer,
                                "could not read late offset GetFrameBuf format") ==
                    3U,
            "late pending offset sceDisplayGetFrameBuf(sync=1) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_get_library = boundary.library();
      const auto reached_after_late_offset_get =
          after_late_offset_get.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_offset_get_library != nullptr &&
          after_late_offset_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cd58U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase + 0x88000U &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_late_offset_get) {
        std::cerr << "after late offset GetFrameBuf actual reason="
                  << static_cast<int>(after_late_offset_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_get_library == nullptr
                          ? "<none>"
                          : after_late_offset_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_get,
            "late offset GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_offset_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_time_library = boundary.library();
      const auto reached_after_late_offset_time =
          after_late_offset_time.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_offset_time_library != nullptr &&
          after_late_offset_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x088246f2U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_time) {
        std::cerr << "after late offset time actual reason="
                  << static_cast<int>(after_late_offset_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_time_library == nullptr
                          ? "<none>"
                          : after_late_offset_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_time,
            "late offset time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_terminate_library = boundary.library();
      const auto reached_after_late_offset_terminate =
          after_late_offset_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_terminate_library != nullptr &&
          after_late_offset_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x08824740U &&
          main.read_gpr(8U) == 0x0881c9cbU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_terminate) {
        std::cerr << "after late offset TerminateThread actual reason="
                  << static_cast<int>(after_late_offset_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_terminate_library == nullptr
                          ? "<none>"
                          : after_late_offset_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_terminate,
            "late offset TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_start_library = boundary.library();
      const auto reached_after_late_offset_start =
          after_late_offset_start.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_offset_start_library != nullptr &&
          after_late_offset_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x088043c4U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_start) {
        std::cerr << "after late offset StartThread actual reason="
                  << static_cast<int>(after_late_offset_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_start_library == nullptr
                          ? "<none>"
                          : after_late_offset_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_start,
            "late offset StartThread did not reach pinned GetFrameBuf");
      const auto after_late_offset_start_top_pointer = main.read_gpr(4U);
      const auto after_late_offset_start_stride_pointer = main.read_gpr(5U);
      const auto after_late_offset_start_format_pointer = main.read_gpr(6U);
      auto after_late_offset_start_get_result =
          pruntime::service_display_import(
              {after_late_offset_start_library->name, boundary.function_nid()},
              main, *memory, display);
      check(after_late_offset_start_get_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                read_guest_word(
                    *memory, main, after_late_offset_start_top_pointer,
                    "could not read after-late-offset-start GetFrameBuf top") ==
                    pmem::kVramPhysicalBase + 0x00088000U &&
                read_guest_word(
                    *memory, main, after_late_offset_start_stride_pointer,
                    "could not read after-late-offset-start GetFrameBuf stride") ==
                    512U &&
                read_guest_word(
                    *memory, main, after_late_offset_start_format_pointer,
                    "could not read after-late-offset-start GetFrameBuf format") ==
                    3U,
            "after-late-offset-start sceDisplayGetFrameBuf(sync=1) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_start_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_start_get_library = boundary.library();
      const auto reached_after_late_offset_start_get =
          after_late_offset_start_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_start_get_library != nullptr &&
          after_late_offset_start_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9d0U &&
          main.read_gpr(5U) == 0x0881cd2cU &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase + 0x00088000U &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_start_get) {
        std::cerr << "after late offset StartThread GetFrameBuf actual reason="
                  << static_cast<int>(after_late_offset_start_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_start_get_library == nullptr
                          ? "<none>"
                          : after_late_offset_start_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_start_get,
            "late offset StartThread GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_offset_start_get_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_start_get_time_library = boundary.library();
      const auto reached_after_late_offset_start_get_time =
          after_late_offset_start_get_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_start_get_time_library != nullptr &&
          after_late_offset_start_get_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824745U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_start_get_time) {
        std::cerr
            << "after late offset StartThread GetFrameBuf time actual reason="
            << static_cast<int>(after_late_offset_start_get_time.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_start_get_time_library == nullptr
                    ? "<none>"
                    : after_late_offset_start_get_time_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_start_get_time,
            "late offset StartThread GetFrameBuf time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_start_get_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_start_get_terminate_library =
          boundary.library();
      const auto reached_after_late_offset_start_get_terminate =
          after_late_offset_start_get_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_start_get_terminate_library != nullptr &&
          after_late_offset_start_get_terminate_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x0882477cU &&
          main.read_gpr(8U) == 0x0881c9f6U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_start_get_terminate) {
        std::cerr
            << "after late offset StartThread GetFrameBuf TerminateThread actual reason="
            << static_cast<int>(after_late_offset_start_get_terminate.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_start_get_terminate_library == nullptr
                    ? "<none>"
                    : after_late_offset_start_get_terminate_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_start_get_terminate,
            "late offset StartThread GetFrameBuf TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_start_get_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_start_get_start_library =
          boundary.library();
      const auto reached_after_late_offset_start_get_start =
          after_late_offset_start_get_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_start_get_start_library != nullptr &&
          after_late_offset_start_get_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804408U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_start_get_start) {
        std::cerr
            << "after late offset StartThread GetFrameBuf StartThread actual reason="
            << static_cast<int>(after_late_offset_start_get_start.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_start_get_start_library == nullptr
                    ? "<none>"
                    : after_late_offset_start_get_start_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_start_get_start,
            "late offset StartThread GetFrameBuf StartThread did not reach pinned GetFrameBuf");
      const auto after_late_offset_sync0_top_pointer = main.read_gpr(4U);
      const auto after_late_offset_sync0_stride_pointer = main.read_gpr(5U);
      const auto after_late_offset_sync0_format_pointer = main.read_gpr(6U);
      auto after_late_offset_sync0_result = pruntime::service_display_import(
          {after_late_offset_start_get_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      const auto after_late_offset_sync0_top = read_guest_word(
          *memory, main, after_late_offset_sync0_top_pointer,
          "could not read after-late-offset sync0 GetFrameBuf top");
      const auto after_late_offset_sync0_stride = read_guest_word(
          *memory, main, after_late_offset_sync0_stride_pointer,
          "could not read after-late-offset sync0 GetFrameBuf stride");
      const auto after_late_offset_sync0_format = read_guest_word(
          *memory, main, after_late_offset_sync0_format_pointer,
          "could not read after-late-offset sync0 GetFrameBuf format");
      check(after_late_offset_sync0_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                after_late_offset_sync0_top == pmem::kVramPhysicalBase &&
                after_late_offset_sync0_stride == 512U &&
                after_late_offset_sync0_format == 3U,
            "after-late-offset sceDisplayGetFrameBuf(sync=0) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_sync0 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_sync0_library = boundary.library();
      const auto reached_after_late_offset_sync0 =
          after_late_offset_sync0.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_offset_sync0_library != nullptr &&
          after_late_offset_sync0_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9fcU &&
          main.read_gpr(5U) == 0x0881cd2cU &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_sync0) {
        std::cerr << "after late offset sync0 GetFrameBuf state top=0x"
                  << std::hex << after_late_offset_sync0_top << " stride=0x"
                  << after_late_offset_sync0_stride << " format=0x"
                  << after_late_offset_sync0_format
                  << " next reason=" << std::dec
                  << static_cast<int>(after_late_offset_sync0.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_sync0_library == nullptr
                          ? "<none>"
                          : after_late_offset_sync0_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_sync0,
            "late offset sync0 GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_offset_sync0_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_sync0_time_library = boundary.library();
      const auto reached_after_late_offset_sync0_time =
          after_late_offset_sync0_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_sync0_time_library != nullptr &&
          after_late_offset_sync0_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824781U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_sync0_time) {
        std::cerr << "after late offset sync0 time actual reason="
                  << static_cast<int>(after_late_offset_sync0_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_sync0_time_library == nullptr
                          ? "<none>"
                          : after_late_offset_sync0_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_sync0_time,
            "late offset sync0 time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_sync0_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_sync0_terminate_library =
          boundary.library();
      const auto reached_after_late_offset_sync0_terminate =
          after_late_offset_sync0_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_sync0_terminate_library != nullptr &&
          after_late_offset_sync0_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x088247baU &&
          main.read_gpr(8U) == 0x0881ca24U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_sync0_terminate) {
        std::cerr << "after late offset sync0 TerminateThread actual reason="
                  << static_cast<int>(after_late_offset_sync0_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_sync0_terminate_library == nullptr
                          ? "<none>"
                          : after_late_offset_sync0_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_sync0_terminate,
            "late offset sync0 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_sync0_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_sync0_start_library = boundary.library();
      const auto reached_after_late_offset_sync0_start =
          after_late_offset_sync0_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_sync0_start_library != nullptr &&
          after_late_offset_sync0_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayWaitVblankStartNid &&
          main.read_gpr(31U) == 0x08804ba0U &&
          main.read_gpr(4U) == 0x08820000U &&
          main.read_gpr(5U) == 1U && main.read_gpr(6U) == 1U &&
          main.read_gpr(7U) == 0x088247bbU &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_sync0_start) {
        std::cerr << "after late offset sync0 StartThread actual reason="
                  << static_cast<int>(after_late_offset_sync0_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_sync0_start_library == nullptr
                          ? "<none>"
                          : after_late_offset_sync0_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_sync0_start,
            "late offset sync0 StartThread did not reach pinned vblank wait");
      auto after_late_offset_vblank_result = pruntime::service_display_import(
          {after_late_offset_sync0_start_library->name, boundary.function_nid()},
          main, *memory, display);
      check(after_late_offset_vblank_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late offset sceDisplayWaitVblankStart was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_library = boundary.library();
      const auto reached_after_late_offset_vblank =
          after_late_offset_vblank.reason == pc::StopReason::InstructionBoundary &&
          !boundary.escaped() && after_late_offset_vblank_library != nullptr &&
          after_late_offset_vblank_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x088043c4U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U &&
          main.read_gpr(7U) == 1U && main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank) {
        std::cerr << "after late offset vblank actual reason="
                  << static_cast<int>(after_late_offset_vblank.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank,
            "late offset vblank did not reach pinned GetFrameBuf");
      const auto after_late_offset_vblank_top_pointer = main.read_gpr(4U);
      const auto after_late_offset_vblank_stride_pointer = main.read_gpr(5U);
      const auto after_late_offset_vblank_format_pointer = main.read_gpr(6U);
      auto after_late_offset_vblank_get_result =
          pruntime::service_display_import(
              {after_late_offset_vblank_library->name, boundary.function_nid()},
              main, *memory, display);
      const auto after_late_offset_vblank_top = read_guest_word(
          *memory, main, after_late_offset_vblank_top_pointer,
          "could not read after-late-offset-vblank GetFrameBuf top");
      const auto after_late_offset_vblank_stride = read_guest_word(
          *memory, main, after_late_offset_vblank_stride_pointer,
          "could not read after-late-offset-vblank GetFrameBuf stride");
      const auto after_late_offset_vblank_format = read_guest_word(
          *memory, main, after_late_offset_vblank_format_pointer,
          "could not read after-late-offset-vblank GetFrameBuf format");
      check(after_late_offset_vblank_get_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                after_late_offset_vblank_top ==
                    pmem::kVramPhysicalBase + 0x00088000U &&
                after_late_offset_vblank_stride == 512U &&
                after_late_offset_vblank_format == 3U,
            "after-late-offset-vblank sceDisplayGetFrameBuf(sync=1) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank_get = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_get_library = boundary.library();
      const auto reached_after_late_offset_vblank_get =
          after_late_offset_vblank_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_get_library != nullptr &&
          after_late_offset_vblank_get_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9d0U &&
          main.read_gpr(5U) == 0x0881cd78U &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase + 0x00088000U &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_get) {
        std::cerr << "after late offset vblank GetFrameBuf state top=0x"
                  << std::hex << after_late_offset_vblank_top << " stride=0x"
                  << after_late_offset_vblank_stride << " format=0x"
                  << after_late_offset_vblank_format << " next reason="
                  << std::dec
                  << static_cast<int>(after_late_offset_vblank_get.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_get_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_get_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_get,
            "late offset vblank GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_offset_vblank_get_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_get_time_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_get_time =
          after_late_offset_vblank_get_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_get_time_library != nullptr &&
          after_late_offset_vblank_get_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x088247bfU &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_get_time) {
        std::cerr << "after late offset vblank GetFrameBuf time actual reason="
                  << static_cast<int>(after_late_offset_vblank_get_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_get_time_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_get_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_get_time,
            "late offset vblank GetFrameBuf time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_terminate_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_terminate =
          after_late_offset_vblank_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_terminate_library != nullptr &&
          after_late_offset_vblank_terminate_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x088247fdU &&
          main.read_gpr(8U) == 0x0881c9f6U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_terminate) {
        std::cerr << "after late offset vblank TerminateThread actual reason="
                  << static_cast<int>(after_late_offset_vblank_terminate.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_terminate_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_terminate_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_terminate,
            "late offset vblank TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_start_library = boundary.library();
      const auto reached_after_late_offset_vblank_start =
          after_late_offset_vblank_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_start_library != nullptr &&
          after_late_offset_vblank_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804408U &&
          main.read_gpr(4U) == 0x09fbfea8U &&
          main.read_gpr(5U) == 0x09fbfeacU &&
          main.read_gpr(6U) == 0x09fbfeb0U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0x0881ce41U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_start) {
        std::cerr << "after late offset vblank StartThread actual reason="
                  << static_cast<int>(after_late_offset_vblank_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_start_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_start,
            "late offset vblank StartThread did not reach pinned GetFrameBuf");
      const auto after_late_offset_vblank_sync0_top_pointer = main.read_gpr(4U);
      const auto after_late_offset_vblank_sync0_stride_pointer = main.read_gpr(5U);
      const auto after_late_offset_vblank_sync0_format_pointer = main.read_gpr(6U);
      auto after_late_offset_vblank_sync0_result =
          pruntime::service_display_import(
              {after_late_offset_vblank_start_library->name,
               boundary.function_nid()},
              main, *memory, display);
      const auto after_late_offset_vblank_sync0_top = read_guest_word(
          *memory, main, after_late_offset_vblank_sync0_top_pointer,
          "could not read after-late-offset-vblank sync0 GetFrameBuf top");
      const auto after_late_offset_vblank_sync0_stride = read_guest_word(
          *memory, main, after_late_offset_vblank_sync0_stride_pointer,
          "could not read after-late-offset-vblank sync0 GetFrameBuf stride");
      const auto after_late_offset_vblank_sync0_format = read_guest_word(
          *memory, main, after_late_offset_vblank_sync0_format_pointer,
          "could not read after-late-offset-vblank sync0 GetFrameBuf format");
      check(after_late_offset_vblank_sync0_result.status ==
                    pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk &&
                after_late_offset_vblank_sync0_top ==
                    pmem::kVramPhysicalBase + 0x00088000U &&
                after_late_offset_vblank_sync0_stride == 512U &&
                after_late_offset_vblank_sync0_format == 3U,
            "after-late-offset-vblank sceDisplayGetFrameBuf(sync=0) was not serviced");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank_sync0 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_sync0_library = boundary.library();
      const auto reached_after_late_offset_vblank_sync0 =
          after_late_offset_vblank_sync0.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_sync0_library != nullptr &&
          after_late_offset_vblank_sync0_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9fcU &&
          main.read_gpr(5U) == 0x0881cd78U &&
          main.read_gpr(6U) == pmem::kVramPhysicalBase + 0x00088000U &&
          main.read_gpr(7U) == 512U && main.read_gpr(8U) == 3U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_sync0) {
        std::cerr << "after late offset vblank sync0 GetFrameBuf state top=0x"
                  << std::hex << after_late_offset_vblank_sync0_top
                  << " stride=0x" << after_late_offset_vblank_sync0_stride
                  << " format=0x" << after_late_offset_vblank_sync0_format
                  << " next reason=" << std::dec
                  << static_cast<int>(after_late_offset_vblank_sync0.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_sync0_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_sync0_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_sync0,
            "late offset vblank sync0 GetFrameBuf did not reach pinned time query");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_offset_vblank_sync0_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_sync0_time_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_sync0_time =
          after_late_offset_vblank_sync0_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_sync0_time_library != nullptr &&
          after_late_offset_vblank_sync0_time_library->name == "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824802U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_sync0_time) {
        std::cerr << "after late offset vblank sync0 time actual reason="
                  << static_cast<int>(after_late_offset_vblank_sync0_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_sync0_time_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_sync0_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_sync0_time,
            "late offset vblank sync0 time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_sync0_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_sync0_terminate_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_sync0_terminate =
          after_late_offset_vblank_sync0_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_sync0_terminate_library != nullptr &&
          after_late_offset_vblank_sync0_terminate_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x08824842U &&
          main.read_gpr(8U) == 0x0881ca24U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_sync0_terminate) {
        std::cerr
            << "after late offset vblank sync0 TerminateThread actual reason="
            << static_cast<int>(after_late_offset_vblank_sync0_terminate.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_sync0_terminate_library == nullptr
                    ? "<none>"
                    : after_late_offset_vblank_sync0_terminate_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_sync0_terminate,
            "late offset vblank sync0 TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_sync0_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_sync0_start_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_sync0_start =
          after_late_offset_vblank_sync0_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_sync0_start_library != nullptr &&
          after_late_offset_vblank_sync0_start_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x1eU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x1eU;
      if (!reached_after_late_offset_vblank_sync0_start) {
        std::cerr << "after late offset vblank sync0 StartThread actual reason="
                  << static_cast<int>(after_late_offset_vblank_sync0_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_sync0_start_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_sync0_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_sync0_start,
            "late offset vblank sync0 StartThread did not reach pinned IoWrite");
      resume_from_import(main, 0x1eU);
      const auto after_late_offset_vblank_iowrite = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite =
          after_late_offset_vblank_iowrite.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_library != nullptr &&
          after_late_offset_vblank_iowrite_library->name == "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x3dU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x3dU;
      if (!reached_after_late_offset_vblank_iowrite) {
        std::cerr << "after late offset vblank IoWrite actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite,
            "late offset vblank IoWrite did not reach pinned next IoWrite");
      resume_from_import(main, 0x3dU);
      const auto after_late_offset_vblank_iowrite_3d = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_3d_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite_3d =
          after_late_offset_vblank_iowrite_3d.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_3d_library != nullptr &&
          after_late_offset_vblank_iowrite_3d_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x3fU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x3fU;
      if (!reached_after_late_offset_vblank_iowrite_3d) {
        std::cerr << "after late offset vblank IoWrite 0x3d actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite_3d.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_3d_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_3d_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite_3d,
            "late offset vblank IoWrite 0x3d did not reach pinned next IoWrite");
      resume_from_import(main, 0x3fU);
      const auto after_late_offset_vblank_iowrite_3f = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_3f_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite_3f =
          after_late_offset_vblank_iowrite_3f.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_3f_library != nullptr &&
          after_late_offset_vblank_iowrite_3f_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x53U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x53U;
      if (!reached_after_late_offset_vblank_iowrite_3f) {
        std::cerr << "after late offset vblank IoWrite 0x3f actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite_3f.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_3f_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_3f_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite_3f,
            "late offset vblank IoWrite 0x3f did not reach pinned next IoWrite");
      resume_from_import(main, 0x53U);
      const auto after_late_offset_vblank_iowrite_53 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_53_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite_53 =
          after_late_offset_vblank_iowrite_53.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_53_library != nullptr &&
          after_late_offset_vblank_iowrite_53_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x3cU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x3cU;
      if (!reached_after_late_offset_vblank_iowrite_53) {
        std::cerr << "after late offset vblank IoWrite 0x53 actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite_53.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_53_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_53_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite_53,
            "late offset vblank IoWrite 0x53 did not reach pinned next IoWrite");
      resume_from_import(main, 0x3cU);
      const auto after_late_offset_vblank_iowrite_3c = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_3c_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite_3c =
          after_late_offset_vblank_iowrite_3c.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_3c_library != nullptr &&
          after_late_offset_vblank_iowrite_3c_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x3eU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x3eU;
      if (!reached_after_late_offset_vblank_iowrite_3c) {
        std::cerr << "after late offset vblank IoWrite 0x3c actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite_3c.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_3c_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_3c_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite_3c,
            "late offset vblank IoWrite 0x3c did not reach pinned next IoWrite");
      resume_from_import(main, 0x3eU);
      const auto after_late_offset_vblank_iowrite_3e = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_3e_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite_3e =
          after_late_offset_vblank_iowrite_3e.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_3e_library != nullptr &&
          after_late_offset_vblank_iowrite_3e_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x43U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x43U;
      if (!reached_after_late_offset_vblank_iowrite_3e) {
        std::cerr << "after late offset vblank IoWrite 0x3e actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite_3e.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_3e_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_3e_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite_3e,
            "late offset vblank IoWrite 0x3e did not reach pinned next IoWrite");
      resume_from_import(main, 0x43U);
      const auto after_late_offset_vblank_iowrite_43 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_43_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite_43 =
          after_late_offset_vblank_iowrite_43.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_43_library != nullptr &&
          after_late_offset_vblank_iowrite_43_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x45U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x45U;
      if (!reached_after_late_offset_vblank_iowrite_43) {
        std::cerr << "after late offset vblank IoWrite 0x43 actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite_43.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_43_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_43_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite_43,
            "late offset vblank IoWrite 0x43 did not reach pinned next IoWrite");
      resume_from_import(main, 0x45U);
      const auto after_late_offset_vblank_iowrite_45 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_45_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite_45 =
          after_late_offset_vblank_iowrite_45.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_45_library != nullptr &&
          after_late_offset_vblank_iowrite_45_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 1U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 1U;
      if (!reached_after_late_offset_vblank_iowrite_45) {
        std::cerr << "after late offset vblank IoWrite 0x45 actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite_45.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_45_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_45_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite_45,
            "late offset vblank IoWrite 0x45 did not reach pinned next IoWrite");
      resume_from_import(main, 1U);
      const auto after_late_offset_vblank_iowrite_1 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_iowrite_1_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_iowrite_1 =
          after_late_offset_vblank_iowrite_1.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_iowrite_1_library != nullptr &&
          after_late_offset_vblank_iowrite_1_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881cd90U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == kHarnessHeapBase + 0x51U &&
          main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 1U;
      if (!reached_after_late_offset_vblank_iowrite_1) {
        std::cerr << "after late offset vblank IoWrite 0x1 actual reason="
                  << static_cast<int>(after_late_offset_vblank_iowrite_1.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_iowrite_1_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_iowrite_1_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_iowrite_1,
            "late offset vblank IoWrite 0x1 did not reach pinned GetSystemTimeWide");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_offset_vblank_tail_time = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_time_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_time =
          after_late_offset_vblank_tail_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_time_library != nullptr &&
          after_late_offset_vblank_tail_time_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824658U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_time) {
        std::cerr << "after late offset vblank tail time actual reason="
                  << static_cast<int>(after_late_offset_vblank_tail_time.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_tail_time_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_tail_time_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_time,
            "late offset vblank tail time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_terminate = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_terminate_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_terminate =
          after_late_offset_vblank_tail_terminate.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_terminate_library != nullptr &&
          after_late_offset_vblank_tail_terminate_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManStartThreadNid &&
          main.read_gpr(31U) == 0x08804f78U &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0x08824662U &&
          main.read_gpr(8U) == 0x0881cd9aU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_terminate) {
        std::cerr
            << "after late offset vblank tail TerminateThread actual reason="
            << static_cast<int>(after_late_offset_vblank_tail_terminate.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_terminate_library == nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_terminate_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_terminate,
            "late offset vblank tail TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_start = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_start_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_start =
          after_late_offset_vblank_tail_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_start_library != nullptr &&
          after_late_offset_vblank_tail_start_library->name == "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804bd8U &&
          main.read_gpr(4U) == 0U && main.read_gpr(5U) == 512U &&
          main.read_gpr(6U) == 3U && main.read_gpr(7U) == 1U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_start) {
        std::cerr << "after late offset vblank tail StartThread actual reason="
                  << static_cast<int>(after_late_offset_vblank_tail_start.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_tail_start_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_tail_start_library->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_start,
            "late offset vblank tail StartThread did not reach pinned display-off SetFrameBuf");
      result = pruntime::service_display_import(
          {after_late_offset_vblank_tail_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late offset vblank tail display-off SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank_tail_display_off = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_display_off_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_display_off =
          after_late_offset_vblank_tail_display_off.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_display_off_library != nullptr &&
          after_late_offset_vblank_tail_display_off_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x08804bf0U &&
          main.read_gpr(4U) == 0U && main.read_gpr(5U) == 512U &&
          main.read_gpr(6U) == 3U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0x0881ce41U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_display_off) {
        std::cerr << "after late offset vblank tail display-off actual reason="
                  << static_cast<int>(
                         after_late_offset_vblank_tail_display_off.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_tail_display_off_library == nullptr
                          ? "<none>"
                          : after_late_offset_vblank_tail_display_off_library
                                ->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_display_off,
            "late offset vblank tail display-off SetFrameBuf did not reach pinned sync0 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_late_offset_vblank_tail_display_off_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "late offset vblank tail sync0 display-off SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank_tail_sync0_display_off =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_sync0_display_off_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_sync0_display_off =
          after_late_offset_vblank_tail_sync0_display_off.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_sync0_display_off_library != nullptr &&
          after_late_offset_vblank_tail_sync0_display_off_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 0U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_sync0_display_off) {
        std::cerr
            << "after late offset vblank tail sync0 display-off actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_sync0_display_off.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_sync0_display_off_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_sync0_display_off_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_sync0_display_off,
            "late offset vblank tail sync0 display-off SetFrameBuf did not reach pinned visible RGB565 SetFrameBuf");
      result = pruntime::service_display_import(
          {after_late_offset_vblank_tail_sync0_display_off_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status ==
                    pruntime::DisplayImportServiceStatus::
                        InvalidFramebufferRequest &&
                main.read_gpr(2U) == pruntime::kSceDisplayErrorInvalidSync,
            "late offset vblank tail visible RGB565 SetFrameBuf should reject immediate non-ABGR after display off");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank_tail_visible_rgb565 = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_rgb565_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_rgb565 =
          after_late_offset_vblank_tail_visible_rgb565.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_rgb565_library != nullptr &&
          after_late_offset_vblank_tail_visible_rgb565_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_visible_rgb565) {
        std::cerr
            << "after late offset vblank tail visible RGB565 actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_rgb565.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_rgb565_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_rgb565_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_rgb565,
            "late offset vblank tail visible RGB565 SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_late_offset_vblank_tail_visible_rgb565_library->name,
           boundary.function_nid()},
          main, *memory, display);
      const auto after_tail_visible_reject_top = read_guest_word(
          *memory, main, 0x09fbfe9cU,
          "could not read tail visible-reject GetFrameBuf top");
      const auto after_tail_visible_reject_stride = read_guest_word(
          *memory, main, 0x09fbfea0U,
          "could not read tail visible-reject GetFrameBuf stride");
      const auto after_tail_visible_reject_format = read_guest_word(
          *memory, main, 0x09fbfea4U,
          "could not read tail visible-reject GetFrameBuf format");
      const auto tail_visible_reject_get_reported =
          result.status == pruntime::DisplayImportServiceStatus::Handled &&
          main.read_gpr(2U) == pruntime::kSceDisplayOk &&
          after_tail_visible_reject_top == 0U &&
          after_tail_visible_reject_stride == 512U &&
          after_tail_visible_reject_format == 3U;
      if (!tail_visible_reject_get_reported) {
        std::cerr << "tail visible-reject GetFrameBuf actual status="
                  << static_cast<int>(result.status) << " v0=0x" << std::hex
                  << main.read_gpr(2U) << " top=0x"
                  << after_tail_visible_reject_top << " stride=0x"
                  << after_tail_visible_reject_stride << " format=0x"
                  << after_tail_visible_reject_format << std::dec << '\n';
      }
      check(tail_visible_reject_get_reported,
            "tail visible-reject GetFrameBuf did not report display-off state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank_tail_visible_reject_get =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_reject_get_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_reject_get =
          after_late_offset_vblank_tail_visible_reject_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_reject_get_library !=
              nullptr &&
          after_late_offset_vblank_tail_visible_reject_get_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c974U &&
          main.read_gpr(5U) == 0x0881cd9cU &&
          main.read_gpr(6U) == pruntime::kSceDisplayErrorInvalidSync &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 512U &&
          main.read_gpr(9U) == 3U;
      if (!reached_after_late_offset_vblank_tail_visible_reject_get) {
        std::cerr
            << "after late offset vblank tail visible-reject GetFrameBuf actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_reject_get.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_reject_get_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_reject_get_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_reject_get,
            "tail visible-reject GetFrameBuf did not reach pinned GetSystemTimeWide");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_offset_vblank_tail_visible_reject_time =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_reject_time_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_reject_time =
          after_late_offset_vblank_tail_visible_reject_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_reject_time_library !=
              nullptr &&
          after_late_offset_vblank_tail_visible_reject_time_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x08824667U &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_visible_reject_time) {
        std::cerr
            << "after late offset vblank tail visible-reject time actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_reject_time.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_reject_time_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_reject_time_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_reject_time,
            "tail visible-reject time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_visible_reject_terminate =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto*
          after_late_offset_vblank_tail_visible_reject_terminate_library =
              boundary.library();
      const auto
          reached_after_late_offset_vblank_tail_visible_reject_terminate =
              after_late_offset_vblank_tail_visible_reject_terminate.reason ==
                  pc::StopReason::InstructionBoundary &&
              !boundary.escaped() &&
              after_late_offset_vblank_tail_visible_reject_terminate_library !=
                  nullptr &&
              after_late_offset_vblank_tail_visible_reject_terminate_library
                      ->name == "ThreadManForUser" &&
              boundary.function_nid() == kThreadManStartThreadNid &&
              main.read_gpr(31U) == 0x08804f78U &&
              main.read_gpr(4U) == kReschedThreadId &&
              main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
              main.read_gpr(7U) == 0x088246b6U &&
              main.read_gpr(8U) == 0x0881c99fU &&
              main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_visible_reject_terminate) {
        std::cerr
            << "after late offset vblank tail visible-reject TerminateThread actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_reject_terminate.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_reject_terminate_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_reject_terminate_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_reject_terminate,
            "tail visible-reject TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_visible_reject_start =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_reject_start_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_reject_start =
          after_late_offset_vblank_tail_visible_reject_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_reject_start_library !=
              nullptr &&
          after_late_offset_vblank_tail_visible_reject_start_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplaySetFrameBufNid &&
          main.read_gpr(31U) == 0x088042f0U &&
          main.read_gpr(4U) == pmem::kVramPhysicalBase &&
          main.read_gpr(5U) == 512U && main.read_gpr(6U) == 3U &&
          main.read_gpr(7U) == 0U && main.read_gpr(8U) == 0U &&
          main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_visible_reject_start) {
        std::cerr
            << "after late offset vblank tail visible-reject StartThread actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_reject_start.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_reject_start_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_reject_start_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_reject_start,
            "tail visible-reject StartThread did not reach pinned immediate ABGR SetFrameBuf");
      result = pruntime::service_display_import(
          {after_late_offset_vblank_tail_visible_reject_start_library->name,
           boundary.function_nid()},
          main, *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled &&
                main.read_gpr(2U) == pruntime::kSceDisplayOk,
            "tail visible ABGR SetFrameBuf should be accepted");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank_tail_visible_abgr = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_abgr_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_abgr =
          after_late_offset_vblank_tail_visible_abgr.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_abgr_library != nullptr &&
          after_late_offset_vblank_tail_visible_abgr_library->name ==
              "sceDisplay" &&
          boundary.function_nid() == kDisplayGetFrameBufNid &&
          main.read_gpr(31U) == 0x08804314U &&
          main.read_gpr(4U) == 0x09fbfe9cU &&
          main.read_gpr(5U) == 0x09fbfea0U &&
          main.read_gpr(6U) == 0x09fbfea4U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == 0U && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_visible_abgr) {
        std::cerr << "after late offset vblank tail visible ABGR actual reason="
                  << static_cast<int>(
                         after_late_offset_vblank_tail_visible_abgr.reason)
                  << " escaped=" << boundary.escaped() << " lib="
                  << (after_late_offset_vblank_tail_visible_abgr_library ==
                              nullptr
                          ? "<none>"
                          : after_late_offset_vblank_tail_visible_abgr_library
                                ->name)
                  << " nid=0x" << std::hex << boundary.function_nid()
                  << " ra=0x" << main.read_gpr(31U) << " a0=0x"
                  << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
                  << " a2=0x" << main.read_gpr(6U) << " a3=0x"
                  << main.read_gpr(7U) << " t0=0x" << main.read_gpr(8U)
                  << " t1=0x" << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_abgr,
            "tail visible ABGR SetFrameBuf did not reach pinned GetFrameBuf");
      result = pruntime::service_display_import(
          {after_late_offset_vblank_tail_visible_abgr_library->name,
           boundary.function_nid()},
          main, *memory, display);
      const auto tail_visible_abgr_top = read_guest_word(
          *memory, main, 0x09fbfe9cU,
          "could not read tail visible ABGR GetFrameBuf top");
      const auto tail_visible_abgr_stride = read_guest_word(
          *memory, main, 0x09fbfea0U,
          "could not read tail visible ABGR GetFrameBuf stride");
      const auto tail_visible_abgr_format = read_guest_word(
          *memory, main, 0x09fbfea4U,
          "could not read tail visible ABGR GetFrameBuf format");
      const auto tail_visible_abgr_get_reported =
          result.status == pruntime::DisplayImportServiceStatus::Handled &&
          main.read_gpr(2U) == pruntime::kSceDisplayOk &&
          tail_visible_abgr_top == pmem::kVramPhysicalBase &&
          tail_visible_abgr_stride == 512U && tail_visible_abgr_format == 3U;
      if (!tail_visible_abgr_get_reported) {
        std::cerr << "tail visible ABGR GetFrameBuf actual status="
                  << static_cast<int>(result.status) << " v0=0x" << std::hex
                  << main.read_gpr(2U) << " top=0x" << tail_visible_abgr_top
                  << " stride=0x" << tail_visible_abgr_stride << " format=0x"
                  << tail_visible_abgr_format << std::dec << '\n';
      }
      check(tail_visible_abgr_get_reported,
            "tail visible ABGR GetFrameBuf did not report visible state");
      resume_from_import(main, main.read_gpr(2U));
      const auto after_late_offset_vblank_tail_visible_abgr_get =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_abgr_get_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_abgr_get =
          after_late_offset_vblank_tail_visible_abgr_get.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_abgr_get_library != nullptr &&
          after_late_offset_vblank_tail_visible_abgr_get_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManGetSystemTimeWideNid &&
          main.read_gpr(31U) == 0x08804de0U &&
          main.read_gpr(4U) == 0x0881c9a4U &&
          main.read_gpr(5U) == 0x0881cdbcU &&
          main.read_gpr(6U) == pruntime::kSceDisplayOk &&
          main.read_gpr(7U) == pmem::kVramPhysicalBase &&
          main.read_gpr(8U) == 512U && main.read_gpr(9U) == 3U;
      if (!reached_after_late_offset_vblank_tail_visible_abgr_get) {
        std::cerr
            << "after late offset vblank tail visible ABGR GetFrameBuf actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_abgr_get.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_abgr_get_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_abgr_get_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_abgr_get,
            "tail visible ABGR GetFrameBuf did not reach pinned GetSystemTimeWide");
      resume_from_import64(main, kHarnessSystemTimeLow, kHarnessSystemTimeHigh);
      const auto after_late_offset_vblank_tail_visible_report_time =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_report_time_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_report_time =
          after_late_offset_vblank_tail_visible_report_time.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_report_time_library !=
              nullptr &&
          after_late_offset_vblank_tail_visible_report_time_library->name ==
              "ThreadManForUser" &&
          boundary.function_nid() == kThreadManTerminateThreadNid &&
          main.read_gpr(31U) == 0x08804eccU &&
          main.read_gpr(4U) == kReschedThreadId &&
          main.read_gpr(5U) == 4U && main.read_gpr(6U) == 2U &&
          main.read_gpr(7U) == 0x088246bbU &&
          main.read_gpr(8U) == 0x0881ce3dU && main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_visible_report_time) {
        std::cerr
            << "after late offset vblank tail visible-report time actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_report_time.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_report_time_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_report_time_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_report_time,
            "tail visible-report time did not reach pinned TerminateThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_visible_report_terminate =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_report_terminate_library =
          boundary.library();
      const auto
          reached_after_late_offset_vblank_tail_visible_report_terminate =
              after_late_offset_vblank_tail_visible_report_terminate.reason ==
                  pc::StopReason::InstructionBoundary &&
              !boundary.escaped() &&
              after_late_offset_vblank_tail_visible_report_terminate_library !=
                  nullptr &&
              after_late_offset_vblank_tail_visible_report_terminate_library
                      ->name == "ThreadManForUser" &&
              boundary.function_nid() == kThreadManStartThreadNid &&
              main.read_gpr(31U) == 0x08804f78U &&
              main.read_gpr(4U) == kReschedThreadId &&
              main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
              main.read_gpr(7U) == 0x08824705U &&
              main.read_gpr(8U) == 0x0881c9cbU &&
              main.read_gpr(9U) == 0x20U;
      if (!reached_after_late_offset_vblank_tail_visible_report_terminate) {
        std::cerr
            << "after late offset vblank tail visible-report TerminateThread actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_report_terminate.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_report_terminate_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_report_terminate_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_report_terminate,
            "tail visible-report TerminateThread did not reach pinned StartThread");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_visible_report_start =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_report_start_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_report_start =
          after_late_offset_vblank_tail_visible_report_start.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_report_start_library !=
              nullptr &&
          after_late_offset_vblank_tail_visible_report_start_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x0fU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x0fU;
      if (!reached_after_late_offset_vblank_tail_visible_report_start) {
        std::cerr
            << "after late offset vblank tail visible-report StartThread actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_report_start.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_report_start_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_report_start_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_report_start,
            "tail visible-report StartThread did not reach pinned IoWrite");
      resume_from_import(main, 0x0fU);
      const auto after_late_offset_vblank_tail_visible_iowrite = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_iowrite_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_iowrite =
          after_late_offset_vblank_tail_visible_iowrite.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_iowrite_library != nullptr &&
          after_late_offset_vblank_tail_visible_iowrite_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x54U && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x54U;
      if (!reached_after_late_offset_vblank_tail_visible_iowrite) {
        std::cerr
            << "after late offset vblank tail visible IoWrite 0x0f actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_iowrite.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_iowrite_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_iowrite_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_iowrite,
            "tail visible-report IoWrite 0x0f did not reach pinned IoWrite 0x54");
      resume_from_import(main, 0x54U);
      const auto after_late_offset_vblank_tail_visible_iowrite_0x54 =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_iowrite_0x54_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_iowrite_0x54 =
          after_late_offset_vblank_tail_visible_iowrite_0x54.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_iowrite_0x54_library !=
              nullptr &&
          after_late_offset_vblank_tail_visible_iowrite_0x54_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U &&
          main.read_gpr(4U) == 1U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(6U) == 0x4fU && main.read_gpr(7U) == 3U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x50U &&
          main.read_gpr(9U) == 0x4fU;
      if (!reached_after_late_offset_vblank_tail_visible_iowrite_0x54) {
        std::cerr
            << "after late offset vblank tail visible IoWrite 0x54 actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_iowrite_0x54.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_iowrite_0x54_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_iowrite_0x54_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_iowrite_0x54,
            "tail visible-report IoWrite 0x54 did not reach pinned IoWrite 0x4f");
      resume_from_import(main, 0x4fU);
      const auto after_late_offset_vblank_tail_visible_iowrite_0x4f =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_iowrite_0x4f_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_iowrite_0x4f =
          after_late_offset_vblank_tail_visible_iowrite_0x4f.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_iowrite_0x4f_library !=
              nullptr &&
          after_late_offset_vblank_tail_visible_iowrite_0x4f_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoCloseNid &&
          main.read_gpr(31U) == 0x08817388U && main.read_gpr(4U) == 3U;
      if (!reached_after_late_offset_vblank_tail_visible_iowrite_0x4f) {
        std::cerr
            << "after late offset vblank tail visible IoWrite 0x4f actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_iowrite_0x4f.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_iowrite_0x4f_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_iowrite_0x4f_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_iowrite_0x4f,
            "tail visible-report IoWrite 0x4f did not reach pinned sceIoClose");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_visible_close = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_close_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_close =
          after_late_offset_vblank_tail_visible_close.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_close_library != nullptr &&
          after_late_offset_vblank_tail_visible_close_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoCloseNid &&
          main.read_gpr(31U) == 0x08817388U && main.read_gpr(4U) == 4U;
      if (!reached_after_late_offset_vblank_tail_visible_close) {
        std::cerr
            << "after late offset vblank tail visible sceIoClose actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_close.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_close_library == nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_close_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_close,
            "tail visible-report sceIoClose did not reach pinned stderr close");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_visible_stderr_close =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto*
          after_late_offset_vblank_tail_visible_stderr_close_library =
              boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_stderr_close =
          after_late_offset_vblank_tail_visible_stderr_close.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_stderr_close_library !=
              nullptr &&
          after_late_offset_vblank_tail_visible_stderr_close_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoOpenNid &&
          main.read_gpr(31U) == 0x0880e098U &&
          main.read_gpr(4U) == 0x09fbfaf8U &&
          main.read_gpr(5U) == 0x602U && main.read_gpr(6U) == 0x1b6U;
      if (!reached_after_late_offset_vblank_tail_visible_stderr_close) {
        std::cerr
            << "after late offset vblank tail visible sceIoClose 4 actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_stderr_close.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_stderr_close_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_stderr_close_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_stderr_close,
            "tail visible-report stderr close did not reach pinned sceIoOpen");
      resume_from_import(main, kHostOutputFd);
      const auto after_late_offset_vblank_tail_visible_reopen = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_reopen_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_reopen =
          after_late_offset_vblank_tail_visible_reopen.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_reopen_library != nullptr &&
          after_late_offset_vblank_tail_visible_reopen_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoGetstatNid &&
          main.read_gpr(31U) == 0x0881835cU &&
          main.read_gpr(4U) == 0x09fbfa28U &&
          main.read_gpr(5U) == 0x09fbf9d0U && main.read_gpr(6U) == 0U;
      if (!reached_after_late_offset_vblank_tail_visible_reopen) {
        std::cerr
            << "after late offset vblank tail visible reopen actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_reopen.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_reopen_library == nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_reopen_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_reopen,
            "tail visible-report reopen did not reach pinned sceIoGetstat");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_visible_getstat =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_getstat_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_getstat =
          after_late_offset_vblank_tail_visible_getstat.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_getstat_library != nullptr &&
          after_late_offset_vblank_tail_visible_getstat_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoLseekNid &&
          main.read_gpr(31U) == 0x0880df18U && main.read_gpr(4U) == 3U &&
          main.read_gpr(5U) == 0xffffffffU &&
          main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
      if (!reached_after_late_offset_vblank_tail_visible_getstat) {
        std::cerr
            << "after late offset vblank tail visible sceIoGetstat actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_getstat.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_getstat_library == nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_getstat_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_getstat,
            "tail visible-report sceIoGetstat did not reach pinned sceIoLseek");
      resume_from_import64(main, 0xffffffffU, 0xffffffffU);
      const auto after_late_offset_vblank_tail_visible_lseek = scheduler.run(
          main, media_engine, *memory, interpreter, 20000U,
          pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_lseek_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_lseek =
          after_late_offset_vblank_tail_visible_lseek.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_lseek_library != nullptr &&
          after_late_offset_vblank_tail_visible_lseek_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoWriteNid &&
          main.read_gpr(31U) == 0x0880e364U && main.read_gpr(4U) == 3U &&
          main.read_gpr(5U) == kHarnessHeapBase + 0x610U &&
          main.read_gpr(6U) == 1U && main.read_gpr(7U) == 0U &&
          main.read_gpr(8U) == kHarnessHeapBase + 0x610U &&
          main.read_gpr(9U) == 1U;
      if (!reached_after_late_offset_vblank_tail_visible_lseek) {
        std::cerr
            << "after late offset vblank tail visible sceIoLseek actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_lseek.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_lseek_library == nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_lseek_library->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_lseek,
            "tail visible-report sceIoLseek did not reach pinned sceIoWrite");
      resume_from_import(main, 1U);
      const auto after_late_offset_vblank_tail_visible_fd3_write =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_fd3_write_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_fd3_write =
          after_late_offset_vblank_tail_visible_fd3_write.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_fd3_write_library != nullptr &&
          after_late_offset_vblank_tail_visible_fd3_write_library->name ==
              "IoFileMgrForUser" &&
          boundary.function_nid() == kIoCloseNid &&
          main.read_gpr(31U) == 0x08817388U && main.read_gpr(4U) == 3U;
      if (!reached_after_late_offset_vblank_tail_visible_fd3_write) {
        std::cerr
            << "after late offset vblank tail visible fd3 IoWrite 0x1 actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_fd3_write.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_fd3_write_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_fd3_write_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_fd3_write,
            "tail visible-report fd3 IoWrite did not reach pinned sceIoClose");
      resume_from_import(main, 0U);
      const auto after_late_offset_vblank_tail_visible_fd3_close =
          scheduler.run(main, media_engine, *memory, interpreter, 20000U,
                        pc::InstructionTiming{}, nullptr, &boundary);
      const auto* after_late_offset_vblank_tail_visible_fd3_close_library =
          boundary.library();
      const auto reached_after_late_offset_vblank_tail_visible_fd3_close =
          after_late_offset_vblank_tail_visible_fd3_close.reason ==
              pc::StopReason::InstructionBoundary &&
          !boundary.escaped() &&
          after_late_offset_vblank_tail_visible_fd3_close_library != nullptr &&
          after_late_offset_vblank_tail_visible_fd3_close_library->name ==
              "LoadExecForUser" &&
          boundary.function_nid() == kLoadExecExitGameNid &&
          main.read_gpr(31U) == 0x08805624U &&
          main.read_gpr(4U) == 0x0881ddf8U && main.read_gpr(5U) == 0U;
      if (!reached_after_late_offset_vblank_tail_visible_fd3_close) {
        std::cerr
            << "after late offset vblank tail visible fd3 sceIoClose actual reason="
            << static_cast<int>(
                   after_late_offset_vblank_tail_visible_fd3_close.reason)
            << " escaped=" << boundary.escaped() << " lib="
            << (after_late_offset_vblank_tail_visible_fd3_close_library ==
                        nullptr
                    ? "<none>"
                    : after_late_offset_vblank_tail_visible_fd3_close_library
                          ->name)
            << " nid=0x" << std::hex << boundary.function_nid() << " ra=0x"
            << main.read_gpr(31U) << " a0=0x" << main.read_gpr(4U)
            << " a1=0x" << main.read_gpr(5U) << " a2=0x"
            << main.read_gpr(6U) << " a3=0x" << main.read_gpr(7U)
            << " t0=0x" << main.read_gpr(8U) << " t1=0x"
            << main.read_gpr(9U) << std::dec << '\n';
      }
      check(reached_after_late_offset_vblank_tail_visible_fd3_close,
            "tail visible-report fd3 sceIoClose did not reach pinned sceKernelExitGame");
      return;
    } else {
      fail("setframebuf.prx reached an unexpected import before display setup");
    }
  }
  fail("setframebuf.prx did not reach sceDisplaySetFrameBuf within the pinned service budget");
}

void verify_fixture(const Fixture& fixture) {
  const auto bytes = read_all(fixture.path);
  check(bytes.size() == fixture.size,
        std::string(fixture.name) + " raw fixture size drifted");
  check(psprecomp::crypto::sha256(bytes).lower_hex() == fixture.sha256,
        std::string(fixture.name) + " raw fixture SHA-256 drifted");
  auto loaded = pb::PrxImage::parse(bytes).load(kLoadAddress);
  check(loaded.entry == kEntryAddress,
        std::string(fixture.name) + " module entry drifted");
  check(loaded.imports.size() == 9U && loaded.exports.empty(),
        std::string(fixture.name) + " import/export inventory drifted");
  verify_display_inventory(fixture, loaded);
  const auto& threadman = require_import(loaded, "ThreadManForUser");
  check(threadman.function_nids.size() == 15U &&
            threadman.function_stubs == fixture.threadman_stub - 80U &&
            threadman.function_nids[9U] == kThreadManGetSystemTimeWideNid &&
            stub_at(threadman, 10U) == fixture.threadman_stub &&
            threadman.function_nids[10U] == kThreadManCreateThreadNid &&
            threadman.function_nids[13U] == kThreadManTerminateThreadNid &&
            threadman.function_nids[14U] == kThreadManGetCurrentPriorityNid,
        std::string(fixture.name) + " ThreadMan CreateThread import drifted");
  verify_threadman_entry_boundaries(fixture, std::move(loaded));
}

}  // namespace

int main() {
  verify_fixture({"display.prx",
                  PSP_DISPLAY_PRX,
                  137834U,
                  "05dd8c3a07f8c92b560f21363565dc6b2cbda9f3054ad74443a100b09626673f",
                  0x0881b3a4U,
                  0x0881b624U});
  verify_fixture({"setframebuf.prx",
                  PSP_SETFRAMEBUF_PRX,
                  145370U,
                  "f1c5f25bc89d51b0ca8d51af38b7d01cdb913a51e7093fb0ca579c6a461f51f2",
                  0x0881c370U,
                  0x0881c5f0U});
  verify_setframebuf_reaches_runtime_display();
  std::cout << "Display PRX boundary tests passed\n";
  return 0;
}
