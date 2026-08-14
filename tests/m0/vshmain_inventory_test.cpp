#include "prx_loader.hpp"
#include "display_import_service.hpp"
#include "display_debug_presenter.hpp"
#include "firmware_asset_path.hpp"
#include "import_boundary.hpp"
#include "interpreter.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"
#include "prx_linker.hpp"
#include "scheduler.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace pb = psprecomp::baremetal;
namespace pc = psprecomp::cpu;
namespace pl = psprecomp::loadcore;
namespace pm = psprecomp::machine;
namespace pmem = psprecomp::memory;
namespace pruntime = psprecomp::runtime;

constexpr std::uint32_t kVshmainLoadAddress = 0x08804000U;
constexpr std::uint32_t kPafLinkedLoadAddress = 0x08900000U;
constexpr std::uint32_t kInitialStack = 0x09fff000U;
constexpr std::uint32_t kInitialReturnSentinel = 0x0badf00dU;
constexpr std::uint32_t kHarnessLwMutexUid = 0x501U;
constexpr std::uint32_t kHarnessFplUid = 0x601U;
constexpr std::uint32_t kHarnessSecondFplUid = 0x602U;
constexpr std::uint32_t kHarnessVshThreadUid = 0x701U;
constexpr std::uint32_t kHarnessGeListId = 0x801U;
constexpr std::uint32_t kHarnessCallbackUid = 0x901U;
constexpr std::uint32_t kHarnessSecondCallbackUid = 0x902U;
constexpr std::uint32_t kHarnessThirdCallbackUid = 0x903U;
constexpr std::uint32_t kHarnessEventFlagUid = 0xa01U;
constexpr std::uint32_t kHarnessPafEventFlagUid = 0xa02U;
constexpr std::uint32_t kHarnessPafSemaUid = 0xa03U;
constexpr std::uint32_t kHarnessRegistryHandle = 0xb01U;
constexpr std::uint32_t kHarnessRegistryCategoryHandle = 0xb02U;
constexpr std::uint32_t kHarnessRegistryTypeInt = 2U;
constexpr std::uint32_t kHarnessRegistryTypeStr = 3U;
constexpr std::uint32_t kHarnessRegistryCategoryVersion = 102U;
constexpr std::uint32_t kHarnessRegistryFontPathKeyHandle = 0U;
constexpr std::uint32_t kHarnessRegistryFontCountKeyHandle = 1U;
constexpr std::uint32_t kHarnessRegistryFontCount = 0x12U;
constexpr std::uint32_t kHarnessImageFontFd = 0xc01U;
constexpr std::uint32_t kHarnessAudioChannel = 0U;
constexpr std::uint32_t kHarnessLoadedModuleUid = 0xd01U;
constexpr std::uint32_t kHarnessFplBlockBase = 0x08b00000U;
constexpr std::uint32_t kHarnessSecondFplBlockBase = 0x09500000U;
constexpr std::uint32_t kHarnessSystemTimeLow = 0x00010000U;
constexpr std::uint64_t kHarnessRtcTick = 0x0000000100000000ULL;
constexpr std::uint32_t kHarnessUmdPresentReady = 0x22U;
constexpr std::uint32_t kHarnessUsbActivated = 0x020U;
constexpr std::uint32_t kHarnessTotalMemoryBytes = 32U * 1024U * 1024U;
constexpr std::uint32_t kHarnessIoNotFound = 0x80010002U;
constexpr std::uint32_t kPspEventWaitOr = 0x01U;
constexpr std::uint32_t kPspEventWaitClearAll = 0x10U;
constexpr std::uint32_t kPspEventWaitClear = 0x20U;
constexpr std::uint32_t kPspEventWaitKnown =
    kPspEventWaitOr | kPspEventWaitClearAll | kPspEventWaitClear;
constexpr std::uint32_t kPspKernelErrorIllegalMode = 0x800200d8U;
constexpr std::uint32_t kPspKernelErrorEvfCond = 0x800201afU;
constexpr std::uint32_t kPspKernelErrorEvfIlpat = 0x800201b1U;

struct HarnessThread final {
  std::uint32_t uid{};
  std::uint32_t entry{};
};

struct HarnessEventFlag final {
  std::uint32_t uid{};
  std::uint32_t attr{};
  std::uint32_t pattern{};
};

struct HarnessOpenFile final {
  std::uint32_t fd{};
  std::string path;
  std::vector<std::uint8_t> bytes;
  std::size_t offset{};
};
constexpr std::size_t kVshmainRawSize = 397158U;
constexpr const char* kVshmainSha256 =
    "dd283103f78db14a8bd08c8aa03ecc01807850baed54fb77b3c38ba7ffff712f";
constexpr std::size_t kPafRawSize = 1744980U;
constexpr const char* kPafSha256 =
    "699413b667199732af0b3cc2379ea65df0c4e2daa7727c6d1bbb757df0160417";
constexpr std::uint32_t kFirstVshmainPafNid = 0x03b20f85U;
constexpr std::size_t kTopmenuPluginRcoRawSize = 38716U;
constexpr const char* kTopmenuPluginRcoSha256 =
    "6d643ef7ab35636e83abee548b0a4371d9f4c12910fb7ed2b46ec0e9b1603dff";
constexpr std::size_t kLatinFontRawSize = 69108U;
constexpr const char* kLatinFontSha256 =
    "9caade8e32074501b721277946a9056585ba92090842db5976339591c0f5b595";

struct LibraryInventory final {
  std::string_view name;
  std::size_t functions{};
  std::size_t variables{};
  std::uint8_t entry_words{};
};

class LinkedVshPafImportBoundary final : public pc::InstructionBoundary {
 public:
  LinkedVshPafImportBoundary(const pb::LoadedPrx& vshmain,
                             const pb::LoadedPrx& paf) noexcept
      : vshmain_(vshmain), paf_(paf) {}

  bool stop_before(const pc::CoreId core,
                   const pc::CpuState& state) noexcept override {
    if (core != pc::CoreId::Main) return false;
    if (state.pc == 0U) {
      stopped_at_zero_pc_ = true;
      return true;
    }
    return stop_inside(paf_, "paf.prx", {}, state.pc) ||
           stop_inside(vshmain_, "vshmain.prx", "scePaf", state.pc);
  }

  [[nodiscard]] const char* module() const noexcept { return module_; }
  [[nodiscard]] const pb::ImportLibrary* library() const noexcept {
    return library_;
  }
  [[nodiscard]] std::size_t function_index() const noexcept {
    return function_index_;
  }
  [[nodiscard]] std::uint32_t function_nid() const noexcept {
    return library_ == nullptr ? 0U : library_->function_nids[function_index_];
  }
  [[nodiscard]] bool stopped_at_zero_pc() const noexcept {
    return stopped_at_zero_pc_;
  }

 private:
  bool stop_inside(const pb::LoadedPrx& loaded, const char* const module,
                   const std::string_view skipped_library,
                   const std::uint32_t pc) noexcept {
    for (const auto& library : loaded.imports) {
      if (!skipped_library.empty() && library.name == skipped_library) {
        continue;
      }
      for (std::size_t index = 0U; index < library.function_nids.size();
           ++index) {
        const auto stub = static_cast<std::uint64_t>(library.function_stubs) +
                          static_cast<std::uint64_t>(index) * 8U;
        if (stub == pc) {
          module_ = module;
          library_ = &library;
          function_index_ = index;
          return true;
        }
      }
    }
    return false;
  }

  const pb::LoadedPrx& vshmain_;
  const pb::LoadedPrx& paf_;
  const char* module_{};
  const pb::ImportLibrary* library_{};
  std::size_t function_index_{};
  bool stopped_at_zero_pc_{};
};

constexpr std::array<LibraryInventory, 40U> kVshmainImports{{
    {"sceGe_user", 3U, 0U, 5U},
    {"sceHttp", 5U, 0U, 5U},
    {"sceNet", 2U, 0U, 5U},
    {"sceNetInet", 2U, 0U, 5U},
    {"sceNetResolver", 2U, 0U, 5U},
    {"sceNetApctl", 2U, 0U, 5U},
    {"sceNetAdhocctl", 2U, 0U, 5U},
    {"sceNp", 2U, 0U, 5U},
    {"sceNpAuth", 2U, 0U, 5U},
    {"sceNpService", 2U, 0U, 5U},
    {"sceNpCommerce2", 2U, 0U, 5U},
    {"sceNpCommerce2Store", 2U, 0U, 5U},
    {"sceNpCommerce2RegCam", 2U, 0U, 5U},
    {"scePspNpDrm_user", 1U, 0U, 5U},
    {"sceOpenPSID", 1U, 0U, 5U},
    {"sceSsl", 2U, 0U, 5U},
    {"sceUtility_netparam_internal", 3U, 0U, 5U},
    {"sceResmgr", 1U, 0U, 5U},
    {"sceMlnBridge", 1U, 0U, 5U},
    {"SysMemUserForUser", 6U, 0U, 5U},
    {"sceDisplay", 1U, 0U, 5U},
    {"sceReg", 11U, 0U, 5U},
    {"sceRtc", 9U, 0U, 5U},
    {"sceUsb", 4U, 0U, 5U},
    {"sceVshBridge", 68U, 0U, 5U},
    {"sceVshCommonGui", 22U, 0U, 5U},
    {"sceVshCommonUtil", 21U, 1U, 6U},
    {"scePaf", 251U, 6U, 6U},
    {"sceMpeg", 2U, 0U, 5U},
    {"sceAtrac3plus", 1U, 0U, 5U},
    {"sceCtrl", 1U, 0U, 5U},
    {"scePower", 7U, 0U, 5U},
    {"sceVaudio", 1U, 0U, 5U},
    {"sceUmdUser", 5U, 0U, 5U},
    {"IoFileMgrForUser", 16U, 0U, 5U},
    {"Kernel_Library", 6U, 0U, 5U},
    {"ModuleMgrForUser", 3U, 0U, 5U},
    {"sceSuspendForUser", 2U, 0U, 5U},
    {"ThreadManForUser", 24U, 0U, 5U},
    {"UtilsForUser", 1U, 0U, 5U},
}};

void check(const bool condition, const std::string& message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

std::vector<std::uint8_t> read_all(const std::string& path);

std::uint16_t read_u16_le(const std::vector<std::uint8_t>& bytes,
                          const std::size_t offset) {
  return static_cast<std::uint16_t>(bytes.at(offset)) |
         (static_cast<std::uint16_t>(bytes.at(offset + 1U)) << 8U);
}

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& bytes,
                          const std::size_t offset) {
  return static_cast<std::uint32_t>(bytes.at(offset)) |
         (static_cast<std::uint32_t>(bytes.at(offset + 1U)) << 8U) |
         (static_cast<std::uint32_t>(bytes.at(offset + 2U)) << 16U) |
         (static_cast<std::uint32_t>(bytes.at(offset + 3U)) << 24U);
}

void write_vsh_bmp_artifact(
    const std::string& path,
    const pruntime::RuntimeDisplayDebugFrame& debug_frame) {
  constexpr std::size_t kBmpHeaderBytes = 54U;
  check(debug_frame.status == psprecomp::display::DisplayControllerStatus::Ok &&
            debug_frame.width != 0U && debug_frame.height != 0U &&
            debug_frame.bmp.size() >= kBmpHeaderBytes &&
            debug_frame.bmp[0] == 'B' && debug_frame.bmp[1] == 'M' &&
            read_u32_le(debug_frame.bmp, 2U) == debug_frame.bmp.size() &&
            read_u32_le(debug_frame.bmp, 10U) == kBmpHeaderBytes &&
            read_u32_le(debug_frame.bmp, 14U) == 40U &&
            read_u32_le(debug_frame.bmp, 18U) == debug_frame.width &&
            static_cast<std::int32_t>(read_u32_le(debug_frame.bmp, 22U)) ==
                -static_cast<std::int32_t>(debug_frame.height) &&
            read_u16_le(debug_frame.bmp, 26U) == 1U &&
            read_u16_le(debug_frame.bmp, 28U) == 24U &&
            read_u32_le(debug_frame.bmp, 30U) == 0U,
        "requested VSH BMP output without a valid latched frame");

  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  check(output.good(), "could not open requested VSH BMP output");
  output.write(reinterpret_cast<const char*>(debug_frame.bmp.data()),
               static_cast<std::streamsize>(debug_frame.bmp.size()));
  check(output.good(), "could not write complete VSH BMP output");
  output.close();

  const auto written = read_all(path);
  check(written == debug_frame.bmp,
        "requested VSH BMP output did not round-trip exactly");
  std::cout << "wrote VSH BMP artifact: " << path << " ("
            << debug_frame.width << 'x' << debug_frame.height << ", "
            << debug_frame.bmp.size() << " bytes)\n";
}

std::vector<std::uint8_t> read_all(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    throw std::runtime_error("could not open " + path);
  }
  return {std::istreambuf_iterator<char>(input),
          std::istreambuf_iterator<char>()};
}

void resume_from_import(pc::CpuState& state, const std::uint32_t return_value) {
  const auto link = state.read_gpr(31U);
  state.write_gpr(2U, return_value);
  state.pc = link;
  state.next_pc = link + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
}

void write_guest_u32(pmem::MachineMemory& memory, const pc::CpuState& state,
                     const std::uint32_t address,
                     const std::uint32_t value) {
  pc::MemoryFault fault;
  check(memory.cpu_write(state, address, value, 4U, fault),
        "could not write guest u32: " + fault.message);
}

void write_guest_u64(pmem::MachineMemory& memory, const pc::CpuState& state,
                     const std::uint32_t address,
                     const std::uint64_t value) {
  write_guest_u32(memory, state, address, static_cast<std::uint32_t>(value));
  write_guest_u32(memory, state, address + 4U,
                  static_cast<std::uint32_t>(value >> 32U));
}

std::uint32_t read_guest_u32(pmem::MachineMemory& memory,
                             const pc::CpuState& state,
                             const std::uint32_t address) {
  pc::MemoryFault fault;
  std::uint32_t value{};
  check(memory.cpu_read(state, pmem::CpuReadKind::Data, address, 4U, value,
                        fault),
        "could not read guest u32: " + fault.message);
  return value;
}

void write_guest_u16(pmem::MachineMemory& memory, const pc::CpuState& state,
                     const std::uint32_t address,
                     const std::uint32_t value) {
  pc::MemoryFault fault;
  check(memory.cpu_write(state, address, value & 0xffffU, 2U, fault),
        "could not write guest u16: " + fault.message);
}

std::string read_guest_string(pmem::MachineMemory& memory,
                              const pc::CpuState& state,
                              const std::uint32_t address) {
  std::string result;
  pc::MemoryFault fault;
  for (std::uint32_t offset = 0U; offset < 96U; ++offset) {
    std::uint32_t value{};
    check(memory.cpu_read(state, pmem::CpuReadKind::Data, address + offset, 1U,
                          value, fault),
          "could not read guest string: " + fault.message);
    if (value == 0U) return result;
    result.push_back(static_cast<char>(value & 0xffU));
  }
  return result;
}

void service_lwmutex_create(pmem::MachineMemory& memory, pc::CpuState& state) {
  const auto workarea = state.read_gpr(4U);
  const auto attr = state.read_gpr(6U);
  const auto initial_count = state.read_gpr(7U);
  write_guest_u32(memory, state, workarea + 0U, initial_count);
  write_guest_u32(memory, state, workarea + 4U, 0U);
  write_guest_u32(memory, state, workarea + 8U, attr);
  write_guest_u32(memory, state, workarea + 12U, 0U);
  write_guest_u32(memory, state, workarea + 16U, kHarnessLwMutexUid);
  write_guest_u32(memory, state, workarea + 20U, 0U);
  write_guest_u32(memory, state, workarea + 24U, 0U);
  write_guest_u32(memory, state, workarea + 28U, 0U);
  resume_from_import(state, 0U);
}

void service_lwmutex_success(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

HarnessThread service_thread_create(pc::CpuState& state,
                                    const std::uint32_t uid =
                                        kHarnessVshThreadUid) {
  HarnessThread thread{uid, state.read_gpr(5U)};
  resume_from_import(state, uid);
  return thread;
}

const HarnessThread* find_thread(const std::vector<HarnessThread>& threads,
                                 const std::uint32_t uid) {
  const auto found =
      std::find_if(threads.begin(), threads.end(),
                   [uid](const HarnessThread& thread) {
                     return thread.uid == uid;
                   });
  return found == threads.end() ? nullptr : &*found;
}

HarnessOpenFile* find_open_file(std::vector<HarnessOpenFile>& open_files,
                                const std::uint32_t fd) {
  const auto found =
      std::find_if(open_files.begin(), open_files.end(),
                   [fd](const HarnessOpenFile& file) {
                     return file.fd == fd;
                   });
  return found == open_files.end() ? nullptr : &*found;
}

void launch_created_thread(pc::CpuState& state, const HarnessThread thread,
                           const std::uint32_t args,
                           const std::uint32_t argp,
                           const std::uint32_t gp) {
  state.pc = thread.entry;
  state.next_pc = thread.entry + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
  state.write_gpr(2U, 0U);
  state.write_gpr(4U, args);
  state.write_gpr(5U, argp);
  state.write_gpr(28U, gp);
  state.write_gpr(29U, kInitialStack - 0x10000U);
  state.write_gpr(31U, kInitialReturnSentinel);
}

void switch_to_next_ready_context(std::vector<pc::CpuState>& ready_contexts,
                                  pc::CpuState& active,
                                  const bool requeue_active) {
  if (ready_contexts.empty()) return;
  if (requeue_active) {
    ready_contexts.push_back(active);
  }
  auto next = ready_contexts.front();
  ready_contexts.erase(ready_contexts.begin());
  next.retired_cycles = std::max(next.retired_cycles, active.retired_cycles);
  active = next;
}

void service_ge_list_enqueue(pc::CpuState& state) {
  resume_from_import(state, kHarnessGeListId);
}

void service_ge_list_sync(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_ge_draw_sync(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_ge_edram_get_addr(pc::CpuState& state) {
  resume_from_import(state, pmem::kVramPhysicalBase);
}

void service_vsh_common_util_config_query(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_vshbridge_success(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_cache_success(pc::CpuState& state) { resume_from_import(state, 0U); }

void service_interrupt_success(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_audio_ch_reserve(pc::CpuState& state,
                              std::uint32_t& next_auto_channel) {
  const auto channel = state.read_gpr(4U);
  resume_from_import(
      state, channel == 0xffffffffU ? next_auto_channel++ : channel);
}

void service_vshbridge_ps_code(pmem::MachineMemory& memory,
                               pc::CpuState& state) {
  const auto output = state.read_gpr(4U);
  write_guest_u16(memory, state, output + 0U, 1U);
  write_guest_u16(memory, state, output + 2U, 5U);
  write_guest_u16(memory, state, output + 4U, 1U);
  write_guest_u16(memory, state, output + 6U, 1U);
  resume_from_import(state, 0U);
}

void service_vshbridge_u32_output_zero(pmem::MachineMemory& memory,
                                       pc::CpuState& state) {
  write_guest_u32(memory, state, state.read_gpr(4U), 0U);
  resume_from_import(state, 0U);
}

void service_vsh_common_util_int_config_read(pmem::MachineMemory& memory,
                                             pc::CpuState& state,
                                             const std::uint32_t value) {
  write_guest_u32(memory, state, state.read_gpr(6U), value);
  resume_from_import(state, 0U);
}

void service_vsh_common_util_config_close(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_vsh_common_util_u32_output_zero(pmem::MachineMemory& memory,
                                             pc::CpuState& state) {
  write_guest_u32(memory, state, state.read_gpr(4U), 0U);
  resume_from_import(state, 0U);
}

void service_ctrl_peek_buffer_positive(pmem::MachineMemory& memory,
                                       pc::CpuState& state) {
  const auto output = state.read_gpr(4U);
  write_guest_u32(memory, state, output + 0U, kHarnessSystemTimeLow);
  write_guest_u32(memory, state, output + 4U, 0U);
  write_guest_u32(memory, state, output + 8U, 0x00008080U);
  write_guest_u32(memory, state, output + 12U, 0U);
  resume_from_import(state, 1U);
}

void service_callback_create(pc::CpuState& state, const std::uint32_t uid) {
  resume_from_import(state, uid);
}

void service_power_register_callback(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_rtc_register_callback(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_rtc_current_tick(pmem::MachineMemory& memory,
                              pc::CpuState& state) {
  write_guest_u64(memory, state, state.read_gpr(4U), kHarnessRtcTick);
  resume_from_import(state, 0U);
}

void service_rtc_current_clock(pmem::MachineMemory& memory,
                               pc::CpuState& state) {
  const auto output = state.read_gpr(4U);
  write_guest_u16(memory, state, output + 0U, 2026U);
  write_guest_u16(memory, state, output + 2U, 1U);
  write_guest_u16(memory, state, output + 4U, 1U);
  write_guest_u16(memory, state, output + 6U, 0U);
  write_guest_u16(memory, state, output + 8U, 0U);
  write_guest_u16(memory, state, output + 10U, 0U);
  write_guest_u32(memory, state, output + 12U, 0U);
  resume_from_import(state, 0U);
}

HarnessEventFlag* find_event_flag(std::vector<HarnessEventFlag>& event_flags,
                                  const std::uint32_t uid) {
  const auto found =
      std::find_if(event_flags.begin(), event_flags.end(),
                   [uid](const HarnessEventFlag& flag) {
                     return flag.uid == uid;
                   });
  return found == event_flags.end() ? nullptr : &*found;
}

bool event_flag_matches(const std::uint32_t pattern,
                        const std::uint32_t bits,
                        const std::uint32_t wait) {
  if ((wait & kPspEventWaitOr) != 0U) {
    return (pattern & bits) != 0U;
  }
  return (pattern & bits) == bits;
}

std::uint32_t apply_event_flag_wait(pmem::MachineMemory& memory,
                                    const pc::CpuState& state,
                                    HarnessEventFlag& flag,
                                    const std::uint32_t bits,
                                    const std::uint32_t wait,
                                    const std::uint32_t output) {
  if (!event_flag_matches(flag.pattern, bits, wait)) {
    if (output != 0U) {
      write_guest_u32(memory, state, output, flag.pattern);
    }
    return kPspKernelErrorEvfCond;
  }

  if (output != 0U) {
    write_guest_u32(memory, state, output, flag.pattern);
  }
  if ((wait & kPspEventWaitClear) != 0U) {
    flag.pattern &= ~bits;
  }
  if ((wait & kPspEventWaitClearAll) != 0U) {
    flag.pattern = 0U;
  }
  return 0U;
}

void service_event_flag_create(std::vector<HarnessEventFlag>& event_flags,
                               pc::CpuState& state,
                               const std::uint32_t uid =
                                   kHarnessEventFlagUid) {
  const HarnessEventFlag flag{uid, state.read_gpr(5U), state.read_gpr(6U)};
  if (auto* existing = find_event_flag(event_flags, uid);
      existing != nullptr) {
    *existing = flag;
  } else {
    event_flags.push_back(flag);
  }
  resume_from_import(state, uid);
}

void service_event_flag_set(std::vector<HarnessEventFlag>& event_flags,
                            pc::CpuState& state) {
  if (auto* flag = find_event_flag(event_flags, state.read_gpr(4U));
      flag != nullptr) {
    flag->pattern |= state.read_gpr(5U);
  }
  resume_from_import(state, 0U);
}

void service_event_flag_clear(std::vector<HarnessEventFlag>& event_flags,
                              pc::CpuState& state) {
  if (auto* flag = find_event_flag(event_flags, state.read_gpr(4U));
      flag != nullptr) {
    flag->pattern &= state.read_gpr(5U);
  }
  resume_from_import(state, 0U);
}

void service_event_flag_poll(std::vector<HarnessEventFlag>& event_flags,
                             pmem::MachineMemory& memory,
                             pc::CpuState& state) {
  const auto wait = state.read_gpr(6U);
  if ((wait & ~kPspEventWaitKnown) != 0U ||
      ((wait & kPspEventWaitClear) != 0U &&
       (wait & kPspEventWaitClearAll) != 0U)) {
    resume_from_import(state, kPspKernelErrorIllegalMode);
    return;
  }
  const auto bits = state.read_gpr(5U);
  if (bits == 0U) {
    resume_from_import(state, kPspKernelErrorEvfIlpat);
    return;
  }

  auto* flag = find_event_flag(event_flags, state.read_gpr(4U));
  check(flag != nullptr, "unknown harness event flag uid");
  const auto result =
      apply_event_flag_wait(memory, state, *flag, bits, wait, state.read_gpr(7U));
  resume_from_import(state, result);
}

void service_sema_create(pc::CpuState& state,
                         const std::uint32_t uid = kHarnessPafSemaUid) {
  resume_from_import(state, uid);
}

void service_sema_wait(pc::CpuState& state) {
  check(state.read_gpr(5U) > 0U, "sceKernelWaitSema requested zero signals");
  resume_from_import(state, 0U);
}

void service_sema_signal(pc::CpuState& state) {
  check(state.read_gpr(5U) > 0U, "sceKernelSignalSema requested zero signals");
  resume_from_import(state, 0U);
}

void service_io_missing(pc::CpuState& state) {
  resume_from_import(state, kHarnessIoNotFound);
}

void service_registry_open(pmem::MachineMemory& memory, pc::CpuState& state) {
  write_guest_u32(memory, state, state.read_gpr(6U), kHarnessRegistryHandle);
  resume_from_import(state, 0U);
}

void service_registry_category_open(pmem::MachineMemory& memory,
                                    pc::CpuState& state) {
  write_guest_u32(memory, state, state.read_gpr(7U),
                  kHarnessRegistryCategoryHandle);
  resume_from_import(state, 0U);
}

void service_registry_category_version_info(pmem::MachineMemory& memory,
                                            pc::CpuState& state) {
  write_guest_u32(memory, state, state.read_gpr(6U), kHarnessRegistryTypeInt);
  write_guest_u32(memory, state, state.read_gpr(7U), 4U);
  resume_from_import(state, 0U);
}

void service_registry_category_version_value(pmem::MachineMemory& memory,
                                             pc::CpuState& state) {
  check(state.read_gpr(7U) >= 4U,
        "category_version registry value output is too small");
  write_guest_u32(memory, state, state.read_gpr(6U),
                  kHarnessRegistryCategoryVersion);
  resume_from_import(state, 0U);
}

void service_registry_font_key_info(pmem::MachineMemory& memory,
                                    pc::CpuState& state) {
  const auto key = read_guest_string(memory, state, state.read_gpr(5U));
  std::uint32_t key_handle{};
  std::uint32_t type{};
  std::uint32_t size{};
  if (key == "path_name") {
    key_handle = kHarnessRegistryFontPathKeyHandle;
    type = kHarnessRegistryTypeStr;
    size = 13U;
  } else if (key == "num_fonts") {
    key_handle = kHarnessRegistryFontCountKeyHandle;
    type = kHarnessRegistryTypeInt;
    size = 4U;
  } else {
    throw std::runtime_error("unexpected PAF font registry key");
  }
  write_guest_u32(memory, state, state.read_gpr(6U), key_handle);
  write_guest_u32(memory, state, state.read_gpr(7U), type);
  const auto size_output =
      read_guest_u32(memory, state, state.read_gpr(29U) + 16U);
  if (size_output != 0U) {
    write_guest_u32(memory, state, size_output, size);
  }
  resume_from_import(state, 0U);
}

void service_registry_success(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_cpu_suspend_intr(pc::CpuState& state) {
  resume_from_import(state, 1U);
}

void check_lwmutex_create_frontier(
    const pc::RunSummary& summary,
    const pb::ImportLibrary* const library,
    const pb::PrxImportBoundary& boundary, const pc::CpuState& state,
    const std::uint32_t instructions, const std::uint32_t return_address,
    const std::uint32_t workarea, const std::uint32_t name,
    const std::uint32_t attr, const std::uint32_t initial_count,
    const char* const label) {
  check(summary.reason == pc::StopReason::InstructionBoundary &&
            summary.instructions == instructions && library != nullptr &&
            library->name == "ThreadManForUser" &&
            boundary.function_index() == 31U &&
            boundary.function_nid() == 0x19cff145U &&
            state.pc == 0x08a5bafcU &&
            state.read_gpr(31U) == return_address &&
            state.read_gpr(4U) == workarea && state.read_gpr(5U) == name &&
            state.read_gpr(6U) == attr &&
            state.read_gpr(7U) == initial_count,
        label);
}

void service_kernel_memset(pmem::MachineMemory& memory, pc::CpuState& state) {
  const auto destination = state.read_gpr(4U);
  const auto value = state.read_gpr(5U) & 0xffU;
  const auto size = state.read_gpr(6U);
  const auto final = static_cast<std::uint64_t>(destination) + size;
  const auto address_space_size =
      static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) +
      1U;
  check(final <= address_space_size,
        "PAF sceKernelMemset request wraps the guest address space");

  for (std::uint32_t offset = 0U; offset < size; ++offset) {
    pc::MemoryFault fault;
    check(memory.cpu_write(state, destination + offset, value, 1U, fault),
          "PAF sceKernelMemset guest write failed: " + fault.message);
  }
  resume_from_import(state, destination);
}

void service_kernel_memcpy(pmem::MachineMemory& memory, pc::CpuState& state) {
  const auto destination = state.read_gpr(4U);
  const auto source = state.read_gpr(5U);
  const auto size = state.read_gpr(6U);
  const auto address_space_size =
      static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) +
      1U;
  check(static_cast<std::uint64_t>(destination) + size <= address_space_size,
        "PAF sceKernelMemcpy destination wraps the guest address space");
  check(static_cast<std::uint64_t>(source) + size <= address_space_size,
        "PAF sceKernelMemcpy source wraps the guest address space");

  std::vector<std::uint8_t> bytes(size);
  for (std::uint32_t offset = 0U; offset < size; ++offset) {
    pc::MemoryFault fault;
    std::uint32_t value{};
    check(memory.cpu_read(state, pmem::CpuReadKind::Data, source + offset, 1U,
                          value, fault),
          "PAF sceKernelMemcpy guest read failed: " + fault.message);
    bytes[offset] = static_cast<std::uint8_t>(value & 0xffU);
  }
  for (std::uint32_t offset = 0U; offset < size; ++offset) {
    pc::MemoryFault fault;
    check(memory.cpu_write(state, destination + offset, bytes[offset], 1U,
                           fault),
          "PAF sceKernelMemcpy guest write failed: " + fault.message);
  }
  resume_from_import(state, destination);
}

void verify_vshmain_inventory() {
#if defined(PSP_VSHMAIN_PRX)
  const auto bytes = read_all(PSP_VSHMAIN_PRX);
  check(bytes.size() == kVshmainRawSize, "vshmain.prx raw size drifted");
  check(psprecomp::crypto::sha256(bytes).lower_hex() == kVshmainSha256,
        "vshmain.prx raw SHA-256 drifted");

  const auto loaded =
      pb::PrxImage::parse(bytes, pb::RelocationDialect::loadcore)
          .load(kVshmainLoadAddress);
  check(loaded.entry == 0x088135f0U, "vshmain.prx entry drifted");
  check(loaded.segments.size() == 2U, "vshmain.prx segment count drifted");
  check(loaded.module_info.has_value() &&
            loaded.module_info->name == "vsh_module",
        "vshmain.prx module info drifted");
  check(loaded.imports.size() == kVshmainImports.size(),
        "vshmain.prx import-library count drifted");
  std::size_t import_functions = 0U;
  std::size_t import_variables = 0U;
  for (std::size_t index = 0U; index < kVshmainImports.size(); ++index) {
    const auto& expected = kVshmainImports[index];
    const auto& actual = loaded.imports[index];
    check(actual.name == expected.name,
          "vshmain.prx import-library order/name drifted at index " +
              std::to_string(index));
    check(actual.function_nids.size() == expected.functions &&
              actual.variable_nids.size() == expected.variables &&
              actual.entry_length_words == expected.entry_words,
          "vshmain.prx import-library inventory drifted for " + actual.name);
    import_functions += actual.function_nids.size();
    import_variables += actual.variable_nids.size();
  }
  check(import_functions == 501U && import_variables == 7U,
        "vshmain.prx import NID aggregate drifted");
  check(loaded.exports.size() == 2U, "vshmain.prx export-library count drifted");
  check(!loaded.exports[0].name.has_value() &&
            loaded.exports[0].function_nids.size() == 2U &&
            loaded.exports[0].variable_nids.size() == 3U,
        "vshmain.prx anonymous export inventory drifted");
  check(loaded.exports[1].name.has_value() &&
            *loaded.exports[1].name == "vsh" &&
            loaded.exports[1].function_nids.size() == 164U &&
            loaded.exports[1].variable_nids.size() == 1U,
        "vshmain.prx named export inventory drifted");
#else
  std::cout << "vshmain inventory test skipped; PSP_VSHMAIN_PRX is not set\n";
#endif
}

void probe_vshmain_first_boundary() {
#if defined(PSP_VSHMAIN_PRX)
  const auto bytes = read_all(PSP_VSHMAIN_PRX);
  auto loaded = pb::PrxImage::parse(bytes, pb::RelocationDialect::loadcore)
                    .load(kVshmainLoadAddress);
  auto memory =
      std::make_shared<pmem::MachineMemory>(pm::MachineProfile::locked_01g_661(0U));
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
                                     10000U, pc::InstructionTiming{}, nullptr,
                                     &boundary);
  const auto* library = boundary.library();
  const auto reached_first_boundary =
      summary.reason == pc::StopReason::InstructionBoundary &&
      summary.instructions == 67U && library != nullptr &&
      library->name == "scePaf" && boundary.function_index() == 3U &&
      boundary.function_nid() == 0x03b20f85U && main.pc == 0x08843010U &&
      main.read_gpr(31U) == 0x0880adf0U &&
      main.read_gpr(4U) == 0x08860c44U &&
      main.read_gpr(5U) == 0x0884aae0U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  if (!reached_first_boundary) {
    std::cerr << "vshmain first boundary reason="
              << static_cast<int>(summary.reason) << " instructions="
              << summary.instructions
              << " lib=" << (library == nullptr ? "<none>" : library->name)
              << " index=" << boundary.function_index() << " nid=0x"
              << std::hex << boundary.function_nid() << " pc=0x" << main.pc
              << " ra=0x" << main.read_gpr(31U) << " a0=0x"
              << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
              << " a2=0x" << main.read_gpr(6U) << " a3=0x"
              << main.read_gpr(7U) << std::dec << '\n';
  }
  check(reached_first_boundary,
        "vshmain.prx did not reach the pinned first scePaf boundary");
#endif
}

void probe_noninteractive_xmb_visual_frontier() {
#if defined(PSP_VSHMAIN_PRX)
  const auto bytes = read_all(PSP_VSHMAIN_PRX);
  auto loaded = pb::PrxImage::parse(bytes, pb::RelocationDialect::loadcore)
                    .load(kVshmainLoadAddress);
  auto memory =
      std::make_shared<pmem::MachineMemory>(pm::MachineProfile::locked_01g_661(0U));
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
  pruntime::RuntimeDisplaySurface display;

  const auto summary = scheduler.run(main, media_engine, *memory, interpreter,
                                     10000U, pc::InstructionTiming{}, nullptr,
                                     &boundary);
  const auto* library = boundary.library();
  const auto debug_frame = pruntime::present_latched_bmp(display, *memory);
  check(summary.reason == pc::StopReason::InstructionBoundary &&
            summary.instructions == 67U && library != nullptr &&
            library->name == "scePaf" && boundary.function_index() == 3U &&
            boundary.function_nid() == kFirstVshmainPafNid &&
            main.pc == 0x08843010U &&
            debug_frame.status ==
                psprecomp::display::DisplayControllerStatus::NoLatchedFramebuffer &&
            debug_frame.bmp.empty(),
        "non-interactive XMB visual probe no longer stops at first PAF "
        "boundary without a latched frame");
#else
  std::cout << "non-interactive XMB visual probe skipped; "
               "PSP_VSHMAIN_PRX is not set\n";
#endif
}

void run_paf_module_start_to_bootstrap_frontier(
    pmem::MachineMemory& memory, const pb::LoadedPrx& paf) {
  pc::CpuState main(pc::CoreId::Main, paf.entry, pc::EntryContext::PspProcess);
  main.write_gpr(4U, 0U);
  main.write_gpr(5U, 0U);
  main.write_gpr(29U, kInitialStack);
  main.write_gpr(31U, kInitialReturnSentinel);
  pc::CpuState media_engine(pc::CoreId::MediaEngine);
  media_engine.runnable = false;
  pc::Interpreter interpreter;
  pc::CooperativeScheduler scheduler;
  pb::PrxImportBoundary boundary(paf);
  std::vector<HarnessEventFlag> event_flags;

  const auto summary = scheduler.run(main, media_engine, memory, interpreter,
                                     10000U, pc::InstructionTiming{}, nullptr,
                                     &boundary);
  const auto* library = boundary.library();
  const auto reached_get_time =
      summary.reason == pc::StopReason::InstructionBoundary &&
      summary.instructions == 4U && library != nullptr &&
      library->name == "ThreadManForUser" && boundary.function_index() == 13U &&
      boundary.function_nid() == 0x369ed59dU && main.pc == 0x08a5ba6cU &&
      main.read_gpr(31U) == 0x08933f14U &&
      main.read_gpr(4U) == 0U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_get_time,
        "PAF module_start did not reach pinned sceKernelGetSystemTimeLow "
        "frontier");

  resume_from_import(main, kHarnessSystemTimeLow);
  const auto after_get_time =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_get_time_library = boundary.library();
  const auto reached_second_get_time =
      after_get_time.reason == pc::StopReason::InstructionBoundary &&
      after_get_time.instructions == 2U && after_get_time_library != nullptr &&
      after_get_time_library->name == "ThreadManForUser" &&
      boundary.function_index() == 13U &&
      boundary.function_nid() == 0x369ed59dU && main.pc == 0x08a5ba6cU &&
      main.read_gpr(31U) == 0x08933f1cU &&
      main.read_gpr(4U) == 0U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_second_get_time,
        "PAF module_start did not reach pinned second "
        "sceKernelGetSystemTimeLow frontier");

  resume_from_import(main, kHarnessSystemTimeLow);
  const auto after_second_get_time =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_second_get_time_library = boundary.library();
  const auto reached_total_mem =
      after_second_get_time.reason == pc::StopReason::InstructionBoundary &&
      after_second_get_time.instructions == 68U &&
      after_second_get_time_library != nullptr &&
      after_second_get_time_library->name == "SysMemUserForUser" &&
      boundary.function_index() == 1U &&
      boundary.function_nid() == 0xacbd88caU && main.pc == 0x08a5b9fcU &&
      main.read_gpr(31U) == 0x08932c2cU && main.read_gpr(4U) == 1U &&
      main.read_gpr(5U) == 0x2710U && main.read_gpr(6U) == 0U &&
      main.read_gpr(7U) == 0U;
  check(reached_total_mem,
        "PAF module_start did not reach pinned sceKernelTotalMemSize frontier");

  resume_from_import(main, kHarnessTotalMemoryBytes);
  const auto after_total_mem =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_total_mem_library = boundary.library();
  const auto reached_create_fpl =
      after_total_mem.reason == pc::StopReason::InstructionBoundary &&
      after_total_mem.instructions == 12U && after_total_mem_library != nullptr &&
      after_total_mem_library->name == "ThreadManForUser" &&
      boundary.function_index() == 0U &&
      boundary.function_nid() == 0xc07bb470U && main.pc == 0x08a5ba04U &&
      main.read_gpr(31U) == 0x08932c6cU &&
      main.read_gpr(4U) == 0x08a5e840U && main.read_gpr(5U) == 2U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0x009d0000U;
  check(reached_create_fpl,
        "PAF module_start did not reach pinned sceKernelCreateFpl frontier");

  resume_from_import(main, kHarnessFplUid);
  const auto after_create_fpl =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_create_fpl_library = boundary.library();
  const auto reached_try_allocate_fpl =
      after_create_fpl.reason == pc::StopReason::InstructionBoundary &&
      after_create_fpl.instructions == 5U &&
      after_create_fpl_library != nullptr &&
      after_create_fpl_library->name == "ThreadManForUser" &&
      boundary.function_index() == 23U &&
      boundary.function_nid() == 0x623ae665U && main.pc == 0x08a5babcU &&
      main.read_gpr(31U) == 0x08932c80U &&
      main.read_gpr(4U) == kHarnessFplUid &&
      main.read_gpr(5U) == 0x08a8d724U && main.read_gpr(6U) == 0U &&
      main.read_gpr(7U) == 0x009d0000U;
  check(reached_try_allocate_fpl,
        "PAF module_start did not reach pinned sceKernelTryAllocateFpl "
        "frontier");

  write_guest_u32(memory, main, main.read_gpr(5U), kHarnessFplBlockBase);
  resume_from_import(main, 0U);
  const auto after_try_allocate_fpl =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_try_allocate_fpl_library = boundary.library();
  const auto reached_second_create_fpl =
      after_try_allocate_fpl.reason == pc::StopReason::InstructionBoundary &&
      after_try_allocate_fpl.instructions == 8U &&
      after_try_allocate_fpl_library != nullptr &&
      after_try_allocate_fpl_library->name == "ThreadManForUser" &&
      boundary.function_index() == 0U &&
      boundary.function_nid() == 0xc07bb470U && main.pc == 0x08a5ba04U &&
      main.read_gpr(31U) == 0x08932ca0U &&
      main.read_gpr(4U) == 0x08a5e858U && main.read_gpr(5U) == 2U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0x00850000U;
  check(reached_second_create_fpl,
        "PAF module_start did not reach pinned second sceKernelCreateFpl "
        "frontier");

  resume_from_import(main, kHarnessSecondFplUid);
  const auto after_second_create_fpl =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_second_create_fpl_library = boundary.library();
  const auto reached_second_try_allocate_fpl =
      after_second_create_fpl.reason == pc::StopReason::InstructionBoundary &&
      after_second_create_fpl.instructions == 5U &&
      after_second_create_fpl_library != nullptr &&
      after_second_create_fpl_library->name == "ThreadManForUser" &&
      boundary.function_index() == 23U &&
      boundary.function_nid() == 0x623ae665U && main.pc == 0x08a5babcU &&
      main.read_gpr(31U) == 0x08932cb4U &&
      main.read_gpr(4U) == kHarnessSecondFplUid &&
      main.read_gpr(5U) == 0x08a8d728U && main.read_gpr(6U) == 0U &&
      main.read_gpr(7U) == 0x00850000U;
  check(reached_second_try_allocate_fpl,
        "PAF module_start did not reach pinned second "
        "sceKernelTryAllocateFpl frontier");

  write_guest_u32(memory, main, main.read_gpr(5U),
                  kHarnessSecondFplBlockBase);
  resume_from_import(main, 0U);
  const auto after_second_try_allocate_fpl =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_second_try_allocate_fpl_library = boundary.library();
  check_lwmutex_create_frontier(
      after_second_try_allocate_fpl, after_second_try_allocate_fpl_library,
      boundary, main, 66U, 0x08a34c8cU, 0x08a907dcU, 0x08a5fe9cU, 0x100U,
      0U,
      "PAF module_start did not reach pinned sceKernelCreateLwMutex "
      "frontier");

  service_lwmutex_create(memory, main);
  const auto after_lwmutex_create =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_lwmutex_create_library = boundary.library();
  const auto reached_suspend_intr =
      after_lwmutex_create.reason == pc::StopReason::InstructionBoundary &&
      after_lwmutex_create.instructions == 103U &&
      after_lwmutex_create_library != nullptr &&
      after_lwmutex_create_library->name == "Kernel_Library" &&
      boundary.function_index() == 2U &&
      boundary.function_nid() == 0x092968f4U && main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c0f0U && main.read_gpr(4U) == 0U &&
      main.read_gpr(5U) == 0x00850000U &&
      main.read_gpr(6U) == kHarnessSecondFplBlockBase &&
      main.read_gpr(7U) == 0x00850000U;
  check(reached_suspend_intr,
        "PAF module_start did not reach pinned sceKernelCpuSuspendIntr "
        "frontier");

  resume_from_import(main, 1U);
  const auto after_suspend =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_suspend_library = boundary.library();
  const auto reached_memset =
      after_suspend.reason == pc::StopReason::InstructionBoundary &&
      after_suspend.instructions == 30U && after_suspend_library != nullptr &&
      after_suspend_library->name == "Kernel_Library" &&
      boundary.function_index() == 0U &&
      boundary.function_nid() == 0xa089eca4U && main.pc == 0x08a5b9a4U &&
      main.read_gpr(31U) == 0x08a3ab2cU &&
      main.read_gpr(4U) == 0x08a94734U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x380U && main.read_gpr(7U) == 0x08a94ab4U;
  check(reached_memset,
        "PAF module_start did not reach pinned sceKernelMemset frontier");

  service_kernel_memset(memory, main);
  const auto after_memset =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_memset_library = boundary.library();
  const auto reached_resume_intr =
      after_memset.reason == pc::StopReason::InstructionBoundary &&
      after_memset.instructions == 760U && after_memset_library != nullptr &&
      after_memset_library->name == "Kernel_Library" &&
      boundary.function_index() == 5U &&
      boundary.function_nid() == 0x5f10d406U && main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c13cU && main.read_gpr(4U) == 1U &&
      main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0U &&
      main.read_gpr(7U) == 0xfffffc00U;
  check(reached_resume_intr,
        "PAF module_start did not reach pinned sceKernelCpuResumeIntr "
        "frontier");

  resume_from_import(main, 0U);
  const auto after_resume_intr =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_resume_intr_library = boundary.library();
  const auto reached_second_suspend_intr =
      after_resume_intr.reason == pc::StopReason::InstructionBoundary &&
      after_resume_intr.instructions == 34U &&
      after_resume_intr_library != nullptr &&
      after_resume_intr_library->name == "Kernel_Library" &&
      boundary.function_index() == 2U &&
      boundary.function_nid() == 0x092968f4U && main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U && main.read_gpr(4U) == 0x0cU &&
      main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0x0cU &&
      main.read_gpr(7U) == 0xfffffc00U;
  check(reached_second_suspend_intr,
        "PAF module_start did not reach pinned second "
        "sceKernelCpuSuspendIntr frontier");

  resume_from_import(main, 1U);
  const auto after_second_suspend =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_second_suspend_library = boundary.library();
  const auto reached_second_resume_intr =
      after_second_suspend.reason == pc::StopReason::InstructionBoundary &&
      after_second_suspend.instructions == 73U &&
      after_second_suspend_library != nullptr &&
      after_second_suspend_library->name == "Kernel_Library" &&
      boundary.function_index() == 5U &&
      boundary.function_nid() == 0x5f10d406U && main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU && main.read_gpr(4U) == 1U &&
      main.read_gpr(5U) == 0U && main.read_gpr(6U) == 0x0cU &&
      main.read_gpr(7U) == 0U;
  check(reached_second_resume_intr,
        "PAF module_start did not reach pinned second sceKernelCpuResumeIntr "
        "frontier");

  resume_from_import(main, 0U);
  const auto after_second_resume_intr =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_second_resume_intr_library = boundary.library();
  check_lwmutex_create_frontier(
      after_second_resume_intr, after_second_resume_intr_library, boundary,
      main, 33U, 0x08933e28U, 0x08a90794U, 0x08a5fe90U, 0x100U, 0U,
      "PAF module_start did not reach pinned second sceKernelCreateLwMutex "
      "frontier");

  service_lwmutex_create(memory, main);
  const auto after_second_lwmutex_create =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_second_lwmutex_create_library = boundary.library();
  check_lwmutex_create_frontier(
      after_second_lwmutex_create, after_second_lwmutex_create_library,
      boundary, main, 68U, 0x08a4c0c4U, 0x08a90710U, 0x08a5ea3cU, 0x100U,
      0U,
      "PAF module_start did not reach pinned third sceKernelCreateLwMutex "
      "frontier");

  service_lwmutex_create(memory, main);
  const auto after_third_lwmutex_create =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_third_lwmutex_create_library = boundary.library();
  check_lwmutex_create_frontier(
      after_third_lwmutex_create, after_third_lwmutex_create_library,
      boundary, main, 24U, 0x08a4c0c4U, 0x08a90734U, 0x08a5ea3cU, 0x100U,
      0U,
      "PAF module_start did not reach pinned fourth sceKernelCreateLwMutex "
      "frontier");

  service_lwmutex_create(memory, main);
  const auto after_fourth_lwmutex_create =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_fourth_lwmutex_create_library = boundary.library();
  check_lwmutex_create_frontier(
      after_fourth_lwmutex_create, after_fourth_lwmutex_create_library,
      boundary, main, 27U, 0x08a4c0c4U, 0x08a90764U, 0x08a5ea3cU, 0x100U,
      0U,
      "PAF module_start did not reach pinned fifth sceKernelCreateLwMutex "
      "frontier");

  service_lwmutex_create(memory, main);
  const auto after_fifth_lwmutex_create =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_fifth_lwmutex_create_library = boundary.library();
  const auto reached_event_flag_create =
      after_fifth_lwmutex_create.reason == pc::StopReason::InstructionBoundary &&
      after_fifth_lwmutex_create.instructions == 110U &&
      after_fifth_lwmutex_create_library != nullptr &&
      after_fifth_lwmutex_create_library->name == "ThreadManForUser" &&
      boundary.function_index() == 20U &&
      boundary.function_nid() == 0x55c20a00U && main.pc == 0x08a5baa4U &&
      main.read_gpr(31U) == 0x08a2f708U &&
      main.read_gpr(4U) == 0x08a5fe54U &&
      main.read_gpr(5U) == 0x200U && main.read_gpr(6U) == 4U &&
      main.read_gpr(7U) == 0U;
  check(reached_event_flag_create,
        "PAF module_start did not reach pinned sceKernelCreateEventFlag "
        "frontier");

  service_event_flag_create(event_flags, main, kHarnessPafEventFlagUid);
  const auto after_event_flag_create =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_event_flag_create_library = boundary.library();
  check_lwmutex_create_frontier(
      after_event_flag_create, after_event_flag_create_library, boundary, main,
      52U, 0x08a2f49cU, 0x08a90640U, 0x08a5fe30U, 0x300U, 0U,
      "PAF module_start did not reach pinned sixth sceKernelCreateLwMutex "
      "frontier");

  service_lwmutex_create(memory, main);
  const auto after_sixth_lwmutex_create =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_sixth_lwmutex_create_library = boundary.library();
  const auto reached_small_memset =
      after_sixth_lwmutex_create.reason ==
          pc::StopReason::InstructionBoundary &&
      after_sixth_lwmutex_create.instructions == 136U &&
      after_sixth_lwmutex_create_library != nullptr &&
      after_sixth_lwmutex_create_library->name == "Kernel_Library" &&
      boundary.function_index() == 0U &&
      boundary.function_nid() == 0xa089eca4U && main.pc == 0x08a5b9a4U &&
      main.read_gpr(31U) == 0x08a2f0c8U &&
      main.read_gpr(4U) == 0x08a904bcU && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x40U && main.read_gpr(7U) == 0x10U;
  check(reached_small_memset,
        "PAF module_start did not reach pinned small sceKernelMemset "
        "frontier");

  service_kernel_memset(memory, main);
  const auto after_small_memset =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  const auto* after_small_memset_library = boundary.library();
  const auto reached_second_small_memset =
      after_small_memset.reason == pc::StopReason::InstructionBoundary &&
      after_small_memset.instructions == 42U &&
      after_small_memset_library != nullptr &&
      after_small_memset_library->name == "Kernel_Library" &&
      boundary.function_index() == 0U &&
      boundary.function_nid() == 0xa089eca4U && main.pc == 0x08a5b9a4U &&
      main.read_gpr(31U) == 0x08a2f0c8U &&
      main.read_gpr(4U) == 0x08a9051cU && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x100U && main.read_gpr(7U) == 0x40U;
  check(reached_second_small_memset,
        "PAF module_start did not reach pinned second small sceKernelMemset "
        "frontier");

  service_kernel_memset(memory, main);
  const auto after_second_small_memset =
      scheduler.run(main, media_engine, memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &boundary);
  auto exploratory_summary = after_second_small_memset;
  for (std::uint32_t step = 0U; step < 80U; ++step) {
    const auto* exploratory_library = boundary.library();
    std::cerr << "module_start explore step=" << step
              << " reason=" << static_cast<int>(exploratory_summary.reason)
              << " instructions=" << exploratory_summary.instructions
              << " lib="
              << (exploratory_library == nullptr ? "<none>"
                                                  : exploratory_library->name)
              << " index=" << boundary.function_index() << " nid=0x"
              << std::hex << boundary.function_nid() << " pc=0x" << main.pc
              << " ra=0x" << main.read_gpr(31U) << " a0=0x"
              << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
              << " a2=0x" << main.read_gpr(6U) << " a3=0x"
              << main.read_gpr(7U) << " manager=0x"
              << read_guest_u32(memory, main, 0x08a8e21cU) << std::dec
              << '\n';
    if (exploratory_summary.reason != pc::StopReason::InstructionBoundary ||
        exploratory_library == nullptr) {
      break;
    }
    const auto name = exploratory_library->name;
    const auto nid = boundary.function_nid();
    if (name == "ThreadManForUser" && nid == 0x19cff145U) {
      service_lwmutex_create(memory, main);
    } else if (name == "ThreadManForUser" && nid == 0x55c20a00U) {
      service_event_flag_create(event_flags, main, kHarnessPafEventFlagUid);
    } else if (name == "ThreadManForUser" && nid == 0xd6da4ba1U) {
      service_sema_create(main);
    } else if (name == "Kernel_Library" && nid == 0xa089eca4U) {
      service_kernel_memset(memory, main);
    } else if (name == "Kernel_Library" && nid == 0x092968f4U) {
      service_cpu_suspend_intr(main);
    } else if (name == "Kernel_Library" && nid == 0x5f10d406U) {
      service_registry_success(main);
    } else if (name == "Kernel_Library" && nid == 0x1839852aU) {
      service_kernel_memcpy(memory, main);
    } else if (name == "Kernel_Library" && nid == 0xbea46419U) {
      service_lwmutex_success(main);
    } else if (name == "Kernel_Library" && nid == 0x15b6446bU) {
      service_lwmutex_success(main);
    } else {
      break;
    }
    exploratory_summary =
        scheduler.run(main, media_engine, memory, interpreter, 10000U,
                      pc::InstructionTiming{}, nullptr, &boundary);
  }
}

void probe_paf_provider_module_start_frontier() {
#if defined(PSP_PAF_PRX)
  auto paf = pb::PrxImage::parse(read_all(PSP_PAF_PRX),
                                 pb::RelocationDialect::loadcore)
                 .load(kPafLinkedLoadAddress);
  auto memory =
      std::make_shared<pmem::MachineMemory>(pm::MachineProfile::locked_01g_661(0U));
  auto adapter = pl::MemoryAdapter::create(memory);
  adapter->attach(paf);
  adapter->seal();

  run_paf_module_start_to_bootstrap_frontier(*memory, paf);
#else
  std::cout << "PAF module_start probe skipped; PSP_PAF_PRX is not set\n";
#endif
}

void probe_vshmain_with_linked_paf_provider_frontier(
    const std::string& bmp_output_path) {
#if defined(PSP_VSHMAIN_PRX) && defined(PSP_PAF_PRX)
  auto vshmain =
      pb::PrxImage::parse(read_all(PSP_VSHMAIN_PRX),
                          pb::RelocationDialect::loadcore)
          .load(kVshmainLoadAddress);
  check(vshmain.module_info.has_value(),
        "linked VSH/PAF probe lost vshmain module info");
  auto paf = pb::PrxImage::parse(read_all(PSP_PAF_PRX),
                                 pb::RelocationDialect::loadcore)
                 .load(kPafLinkedLoadAddress);

  const auto vshmain_paf_import =
      std::find_if(vshmain.imports.begin(), vshmain.imports.end(),
                   [](const auto& library) { return library.name == "scePaf"; });
  const auto paf_export =
      std::find_if(paf.exports.begin(), paf.exports.end(),
                   [](const auto& library) {
                     return library.name.has_value() &&
                            *library.name == "scePaf";
                   });
  check(vshmain_paf_import != vshmain.imports.end() &&
            paf_export != paf.exports.end(),
        "linked VSH/PAF probe lost its provider tables");
  const auto import_index = static_cast<std::size_t>(
      std::distance(vshmain.imports.begin(), vshmain_paf_import));
  const pb::ResidentLibrary resident{&*paf_export, pb::LibraryPrivilege::user,
                                     nullptr, nullptr};
  const auto function_report =
      pb::link_function_imports(vshmain, import_index,
                                pb::LibraryPrivilege::user, {resident});
  check(function_report.status == pb::FunctionLinkStatus::linked &&
            function_report.direct_stubs == 251U &&
            function_report.unresolved_stubs == 0U &&
            function_report.pending_variable_stubs == 6U,
        "vshmain scePaf function imports did not link to paf.prx");
  auto variables = pb::prepare_variable_relocations(
      vshmain, import_index, resident, pb::LibraryPrivilege::user,
      pb::VariableRelocationMode::link);
  check(variables.status() == pb::VariableRelocationStatus::applied &&
            variables.report().variable_stubs == 6U,
        "vshmain scePaf variable imports did not prepare against paf.prx");
  const auto variable_report =
      pb::apply_prepared_variable_relocations(vshmain, variables);
  check(variable_report.status == pb::VariableRelocationStatus::applied &&
            variable_report.variable_stubs == 6U,
        "vshmain scePaf variable imports did not apply against paf.prx");

  auto memory =
      std::make_shared<pmem::MachineMemory>(pm::MachineProfile::locked_01g_661(0U));
  auto adapter = pl::MemoryAdapter::create(memory);
  adapter->attach(vshmain);
  adapter->attach(paf);
  adapter->seal();
  run_paf_module_start_to_bootstrap_frontier(*memory, paf);

  pc::CpuState main(pc::CoreId::Main, vshmain.entry,
                    pc::EntryContext::PspProcess);
  main.write_gpr(4U, 0U);
  main.write_gpr(5U, 0U);
  main.write_gpr(29U, kInitialStack);
  main.write_gpr(31U, kInitialReturnSentinel);
  pc::CpuState media_engine(pc::CoreId::MediaEngine);
  media_engine.runnable = false;
  pc::Interpreter interpreter;
  pc::CooperativeScheduler scheduler;
  LinkedVshPafImportBoundary linked_boundary(vshmain, paf);
  pruntime::RuntimeDisplaySurface display;
  bool wrote_bmp = false;
  std::uint32_t next_file_fd = kHarnessImageFontFd;
  std::vector<HarnessOpenFile> open_files;
  std::uint32_t next_audio_channel = kHarnessAudioChannel;
  std::uint32_t next_callback_uid = kHarnessCallbackUid;
  std::uint32_t next_thread_uid = kHarnessVshThreadUid;
  std::uint32_t next_loaded_module_uid = kHarnessLoadedModuleUid;
  std::vector<HarnessThread> harness_threads;
  std::vector<pc::CpuState> ready_contexts;
  std::vector<HarnessEventFlag> event_flags;
  const auto capture_latched_bmp = [&] {
    if (bmp_output_path.empty() || wrote_bmp) return;
    const auto debug_frame = pruntime::present_latched_bmp(display, *memory);
    if (debug_frame.status != psprecomp::display::DisplayControllerStatus::Ok) {
      return;
    }
    write_vsh_bmp_artifact(bmp_output_path, debug_frame);
    wrote_bmp = true;
  };
  const auto service_flash0_open = [&] {
    const auto path = read_guest_string(*memory, main, main.read_gpr(4U));
#if defined(PSP_FIRMWARE_FLASH0)
    pruntime::Flash0HostPathRouter router(PSP_FIRMWARE_FLASH0);
    const auto opened = router.read_file(path);
    if (opened.status != pruntime::Flash0HostPathStatus::Ok) {
      service_io_missing(main);
      return;
    }
    const auto fd = next_file_fd++;
    open_files.push_back(HarnessOpenFile{fd, path, opened.bytes, 0U});
    resume_from_import(main, fd);
#else
    static_cast<void>(path);
    service_io_missing(main);
#endif
  };
  const auto service_flash0_read = [&] {
    auto* file = find_open_file(open_files, main.read_gpr(4U));
    check(file != nullptr, "VSH/PAF sceIoRead used an unexpected file descriptor");
    const auto destination = main.read_gpr(5U);
    const auto requested = main.read_gpr(6U);
    const auto remaining = file->bytes.size() - file->offset;
    const auto copied = std::min<std::size_t>(requested, remaining);
    for (std::size_t offset = 0U; offset < copied; ++offset) {
      pc::MemoryFault fault;
      check(memory->cpu_write(main,
                              destination + static_cast<std::uint32_t>(offset),
                              file->bytes[file->offset + offset], 1U,
                              fault),
            "VSH/PAF sceIoRead guest write failed: " + fault.message);
    }
    file->offset += copied;
    resume_from_import(main, static_cast<std::uint32_t>(copied));
  };
  const auto service_flash0_lseek = [&] {
    auto* file = find_open_file(open_files, main.read_gpr(4U));
    check(file != nullptr,
          "VSH/PAF sceIoLseek used an unexpected file descriptor");
    const auto offset = static_cast<std::int32_t>(main.read_gpr(5U));
    const auto whence = main.read_gpr(7U);
    std::int64_t base = 0;
    if (whence == 1U) {
      base = static_cast<std::int64_t>(file->offset);
    } else if (whence == 2U) {
      base = static_cast<std::int64_t>(file->bytes.size());
    } else {
      check(whence == 0U, "VSH/PAF sceIoLseek used unknown whence");
    }
    const auto position = base + offset;
    check(position >= 0 &&
              static_cast<std::uint64_t>(position) <= file->bytes.size(),
          "VSH/PAF sceIoLseek moved outside the file");
    file->offset = static_cast<std::size_t>(position);
    resume_from_import(main, static_cast<std::uint32_t>(file->offset));
    main.write_gpr(3U, 0U);
  };
  const auto service_flash0_close = [&] {
    const auto fd = main.read_gpr(4U);
    const auto found =
        std::find_if(open_files.begin(), open_files.end(),
                     [fd](const HarnessOpenFile& file) {
                       return file.fd == fd;
                     });
    check(found != open_files.end(),
          "VSH/PAF sceIoClose used an unexpected file descriptor");
    open_files.erase(found);
    resume_from_import(main, 0U);
  };

  const auto summary = scheduler.run(main, media_engine, *memory, interpreter,
                                     10000U, pc::InstructionTiming{}, nullptr,
                                     &linked_boundary);
  const auto* library = linked_boundary.library();
  const auto debug_frame = pruntime::present_latched_bmp(display, *memory);
  capture_latched_bmp();
  const auto reached_linked_frontier =
      summary.reason == pc::StopReason::InstructionBoundary &&
      summary.instructions == 75U &&
      library != nullptr && library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 31U &&
      linked_boundary.function_nid() == 0x19cff145U &&
      main.pc == 0x08a5bafcU &&
      main.read_gpr(31U) == 0x08a2f49cU &&
      main.read_gpr(4U) == 0x08860c44U &&
      main.read_gpr(5U) == 0x0884aae0U &&
      main.read_gpr(6U) == 0x300U && main.read_gpr(7U) == 0U &&
      debug_frame.status ==
          psprecomp::display::DisplayControllerStatus::NoLatchedFramebuffer &&
      debug_frame.bmp.empty();
  if (!reached_linked_frontier) {
    std::cerr << "linked VSH/PAF frontier reason="
              << static_cast<int>(summary.reason)
              << " instructions=" << summary.instructions
              << " lib=" << (library == nullptr ? "<none>" : library->name)
              << " index=" << linked_boundary.function_index() << " nid=0x"
              << std::hex << linked_boundary.function_nid() << " pc=0x"
              << main.pc << " ra=0x" << main.read_gpr(31U) << " a0=0x"
              << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
              << " a2=0x" << main.read_gpr(6U) << " a3=0x"
              << main.read_gpr(7U) << std::dec << '\n';
  }
  check(reached_linked_frontier,
        "linked VSH/PAF probe did not reach pinned ThreadMan no-frame frontier");
  service_lwmutex_create(*memory, main);
  const auto after_lwmutex =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_lwmutex_library = linked_boundary.library();
  const auto reached_suspend_intr =
      after_lwmutex.reason == pc::StopReason::InstructionBoundary &&
      after_lwmutex.instructions == 43U && after_lwmutex_library != nullptr &&
      after_lwmutex_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0x0cU && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x0cU && main.read_gpr(7U) == 0U;
  if (!reached_suspend_intr) {
    std::cerr << "after PAF LwMutex frontier reason="
              << static_cast<int>(after_lwmutex.reason)
              << " instructions=" << after_lwmutex.instructions
              << " lib="
              << (after_lwmutex_library == nullptr
                      ? "<none>"
                      : after_lwmutex_library->name)
              << " index=" << linked_boundary.function_index() << " nid=0x"
              << std::hex << linked_boundary.function_nid() << " pc=0x"
              << main.pc << " ra=0x" << main.read_gpr(31U) << " a0=0x"
              << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
              << " a2=0x" << main.read_gpr(6U) << " a3=0x"
              << main.read_gpr(7U) << std::dec << '\n';
  }
  check(reached_suspend_intr,
        "serviced PAF LwMutex probe did not reach pinned CpuSuspendIntr "
        "frontier");
  resume_from_import(main, 1U);
  const auto after_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_suspend_library = linked_boundary.library();
  const auto reached_resume_intr =
      after_suspend.reason == pc::StopReason::InstructionBoundary &&
      after_suspend.instructions == 73U && after_suspend_library != nullptr &&
      after_suspend_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x0cU && main.read_gpr(7U) == 0U;
  if (!reached_resume_intr) {
    std::cerr << "after PAF CpuSuspendIntr frontier reason="
              << static_cast<int>(after_suspend.reason)
              << " instructions=" << after_suspend.instructions
              << " lib="
              << (after_suspend_library == nullptr
                      ? "<none>"
                      : after_suspend_library->name)
              << " index=" << linked_boundary.function_index() << " nid=0x"
              << std::hex << linked_boundary.function_nid() << " pc=0x"
              << main.pc << " ra=0x" << main.read_gpr(31U) << " a0=0x"
              << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
              << " a2=0x" << main.read_gpr(6U) << " a3=0x"
              << main.read_gpr(7U) << std::dec << '\n';
  }
  check(reached_resume_intr,
        "serviced PAF CpuSuspendIntr probe did not reach pinned "
        "CpuResumeIntr frontier");

  resume_from_import(main, 0U);
  const auto after_resume_intr =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_resume_intr_library = linked_boundary.library();
  const auto reached_total_mem =
      after_resume_intr.reason == pc::StopReason::InstructionBoundary &&
      after_resume_intr.instructions == 4069U &&
      after_resume_intr_library != nullptr &&
      after_resume_intr_library->name == "SysMemUserForUser" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0xacbd88caU &&
      main.pc == 0x08842df0U &&
      main.read_gpr(31U) == 0x0880a840U &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x08860ae0U &&
      main.read_gpr(7U) == 0x08860000U;
  check(reached_total_mem,
        "serviced PAF CpuResumeIntr probe did not reach pinned "
        "sceKernelTotalMemSize frontier");

  resume_from_import(main, kHarnessTotalMemoryBytes);
  const auto after_total_mem =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_total_mem_library = linked_boundary.library();
  const auto reached_large_pool_suspend_intr =
      after_total_mem.reason == pc::StopReason::InstructionBoundary &&
      after_total_mem.instructions == 51U &&
      after_total_mem_library != nullptr &&
      after_total_mem_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0x00800000U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x00800000U &&
      main.read_gpr(7U) == 0x08860000U;
  check(reached_large_pool_suspend_intr,
        "serviced VSH sceKernelTotalMemSize probe did not reach pinned "
        "large-pool CpuSuspendIntr frontier");

  resume_from_import(main, 1U);
  const auto after_large_pool_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_large_pool_suspend_library = linked_boundary.library();
  const auto reached_large_pool_resume_intr =
      after_large_pool_suspend.reason == pc::StopReason::InstructionBoundary &&
      after_large_pool_suspend.instructions == 73U &&
      after_large_pool_suspend_library != nullptr &&
      after_large_pool_suspend_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x00800000U && main.read_gpr(7U) == 0U;
  check(reached_large_pool_resume_intr,
        "serviced VSH large-pool CpuSuspendIntr probe did not reach pinned "
        "CpuResumeIntr frontier");

  resume_from_import(main, 0U);
  const auto after_large_pool_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_large_pool_resume_library = linked_boundary.library();
  const auto reached_vsh_lwmutex_create =
      after_large_pool_resume.reason == pc::StopReason::InstructionBoundary &&
      after_large_pool_resume.instructions == 76U &&
      after_large_pool_resume_library != nullptr &&
      after_large_pool_resume_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 23U &&
      linked_boundary.function_nid() == 0x19cff145U &&
      main.pc == 0x08842ec0U &&
      main.read_gpr(31U) == 0x08841cb4U &&
      main.read_gpr(4U) == 0x0885f3c8U &&
      main.read_gpr(5U) == 0x08847bc0U &&
      main.read_gpr(6U) == 0x100U && main.read_gpr(7U) == 0U;
  check(reached_vsh_lwmutex_create,
        "serviced VSH large-pool CpuResumeIntr probe did not reach pinned "
        "VSH sceKernelCreateLwMutex frontier");

  service_lwmutex_create(*memory, main);
  const auto after_vsh_lwmutex_create =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vsh_lwmutex_create_library = linked_boundary.library();
  const auto reached_vsh_small_suspend_intr =
      after_vsh_lwmutex_create.reason == pc::StopReason::InstructionBoundary &&
      after_vsh_lwmutex_create.instructions == 51U &&
      after_vsh_lwmutex_create_library != nullptr &&
      after_vsh_lwmutex_create_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0x20U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x20U && main.read_gpr(7U) == 0U;
  check(reached_vsh_small_suspend_intr,
        "serviced VSH sceKernelCreateLwMutex probe did not reach pinned "
        "small-pool CpuSuspendIntr frontier");

  resume_from_import(main, 1U);
  const auto after_vsh_small_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vsh_small_suspend_library = linked_boundary.library();
  const auto reached_vsh_small_resume_intr =
      after_vsh_small_suspend.reason == pc::StopReason::InstructionBoundary &&
      after_vsh_small_suspend.instructions == 73U &&
      after_vsh_small_suspend_library != nullptr &&
      after_vsh_small_suspend_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x20U && main.read_gpr(7U) == 0U;
  check(reached_vsh_small_resume_intr,
        "serviced VSH small-pool CpuSuspendIntr probe did not reach pinned "
        "CpuResumeIntr frontier");

  resume_from_import(main, 0U);
  const auto after_vsh_small_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vsh_small_resume_library = linked_boundary.library();
  const auto reached_vshbridge_mode_frontier =
      after_vsh_small_resume.reason == pc::StopReason::InstructionBoundary &&
      after_vsh_small_resume.instructions == 67U &&
      after_vsh_small_resume_library != nullptr &&
      after_vsh_small_resume_library->name == "sceVshBridge" &&
      linked_boundary.function_index() == 7U &&
      linked_boundary.function_nid() == 0x21c243feU &&
      main.pc == 0x08843970U &&
      main.read_gpr(31U) == 0x0880a714U &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 1U &&
      main.read_gpr(6U) == 0x20U && main.read_gpr(7U) == 0U;
  check(reached_vshbridge_mode_frontier,
        "serviced VSH small-pool CpuResumeIntr probe did not reach pinned "
        "sceVshBridge mode frontier");

  resume_from_import(main, 0U);
  const auto after_vshbridge_mode =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vshbridge_mode_library = linked_boundary.library();
  const auto reached_set_compiled_sdk_version =
      after_vshbridge_mode.reason == pc::StopReason::InstructionBoundary &&
      after_vshbridge_mode.instructions == 107U &&
      after_vshbridge_mode_library != nullptr &&
      after_vshbridge_mode_library->name == "SysMemUserForUser" &&
      linked_boundary.function_index() == 1U &&
      linked_boundary.function_nid() == 0x358ca1bbU &&
      main.pc == 0x08842de0U &&
      main.read_gpr(31U) == 0x08818f28U &&
      main.read_gpr(4U) == 0x06060110U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x20U && main.read_gpr(7U) == 0U;
  check(reached_set_compiled_sdk_version,
        "serviced sceVshBridge mode probe did not reach pinned "
        "sceKernelSetCompiledSdkVersion606 frontier");

  resume_from_import(main, 0U);
  const auto after_set_compiled_sdk_version =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_set_compiled_sdk_version_library =
      linked_boundary.library();
  const auto reached_set_compiler_version =
      after_set_compiled_sdk_version.reason ==
          pc::StopReason::InstructionBoundary &&
      after_set_compiled_sdk_version.instructions == 3U &&
      after_set_compiled_sdk_version_library != nullptr &&
      after_set_compiled_sdk_version_library->name == "SysMemUserForUser" &&
      linked_boundary.function_index() == 4U &&
      linked_boundary.function_nid() == 0xf77d77cbU &&
      main.pc == 0x08842df8U &&
      main.read_gpr(31U) == 0x08818f34U &&
      main.read_gpr(4U) == 0x30306U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x20U && main.read_gpr(7U) == 0U;
  check(reached_set_compiler_version,
        "serviced sceKernelSetCompiledSdkVersion606 probe did not reach "
        "pinned sceKernelSetCompilerVersion frontier");

  resume_from_import(main, 0U);
  const auto after_set_compiler_version =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_set_compiler_version_library = linked_boundary.library();
  const auto reached_create_thread =
      after_set_compiler_version.reason ==
          pc::StopReason::InstructionBoundary &&
      after_set_compiler_version.instructions == 10U &&
      after_set_compiler_version_library != nullptr &&
      after_set_compiler_version_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 15U &&
      linked_boundary.function_nid() == 0x446d8de6U &&
      main.pc == 0x08842e80U &&
      main.read_gpr(31U) == 0x08818f5cU &&
      main.read_gpr(4U) == 0x08848108U &&
      main.read_gpr(5U) == 0x08818d14U &&
      main.read_gpr(6U) == 0x20U && main.read_gpr(7U) == 0x10000U;
  check(reached_create_thread,
        "serviced sceKernelSetCompilerVersion probe did not reach pinned "
        "sceKernelCreateThread frontier");

  const auto vsh_thread = service_thread_create(main, next_thread_uid++);
  harness_threads.push_back(vsh_thread);
  const auto after_create_thread =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_create_thread_library = linked_boundary.library();
  const auto reached_vsh_thread_memset =
      after_create_thread.reason == pc::StopReason::InstructionBoundary &&
      after_create_thread.instructions == 8U &&
      after_create_thread_library != nullptr &&
      after_create_thread_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0xa089eca4U &&
      main.pc == 0x08842d90U &&
      main.read_gpr(31U) == 0x08818f7cU &&
      main.read_gpr(4U) == 0x09ffeee0U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x100U && main.read_gpr(7U) == 0x10000U;
  check(reached_vsh_thread_memset,
        "serviced sceKernelCreateThread probe did not reach pinned "
        "thread memset frontier");

  service_kernel_memset(*memory, main);
  const auto after_vsh_thread_memset =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vsh_thread_memset_library = linked_boundary.library();
  const auto reached_vsh_get_time =
      after_vsh_thread_memset.reason == pc::StopReason::InstructionBoundary &&
      after_vsh_thread_memset.instructions == 2U &&
      after_vsh_thread_memset_library != nullptr &&
      after_vsh_thread_memset_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 12U &&
      linked_boundary.function_nid() == 0x369ed59dU &&
      main.pc == 0x08842e68U &&
      main.read_gpr(31U) == 0x08818f84U &&
      main.read_gpr(4U) == 0x09ffeee0U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x100U && main.read_gpr(7U) == 0x10000U;
  check(reached_vsh_get_time,
        "serviced VSH thread memset probe did not reach pinned "
        "sceKernelGetSystemTimeLow frontier");

  resume_from_import(main, kHarnessSystemTimeLow);
  const auto after_vsh_get_time =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vsh_get_time_library = linked_boundary.library();
  const auto reached_start_thread =
      after_vsh_get_time.reason == pc::StopReason::InstructionBoundary &&
      after_vsh_get_time.instructions == 5U &&
      after_vsh_get_time_library != nullptr &&
      after_vsh_get_time_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 8U &&
      linked_boundary.function_nid() == 0xf475845dU &&
      main.pc == 0x08842e48U &&
      main.read_gpr(31U) == 0x08818f98U &&
      main.read_gpr(4U) == kHarnessVshThreadUid &&
      main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x09ffeee0U &&
      main.read_gpr(7U) == 0x10000U;
  check(reached_start_thread,
        "serviced VSH sceKernelGetSystemTimeLow probe did not reach pinned "
        "sceKernelStartThread frontier");

  auto vsh_parent_context = main;
  resume_from_import(vsh_parent_context, 0U);
  ready_contexts.push_back(vsh_parent_context);
  launch_created_thread(main, vsh_thread, main.read_gpr(5U),
                        main.read_gpr(6U),
                        vshmain.module_info->global_pointer);
  const auto after_start_thread =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_start_thread_library = linked_boundary.library();
  const auto reached_dcache_writeback_all =
      after_start_thread.reason == pc::StopReason::InstructionBoundary &&
      after_start_thread.instructions == 62U &&
      after_start_thread_library != nullptr &&
      after_start_thread_library->name == "UtilsForUser" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0x79d1c3faU &&
      main.pc == 0x08842ec8U &&
      main.read_gpr(31U) == 0x08817e54U &&
      main.read_gpr(4U) == 0x0a85979cU &&
      main.read_gpr(5U) == 0x0a8597a0U &&
      main.read_gpr(6U) == 0x0a000000U &&
      main.read_gpr(7U) == 0x08860000U;
  check(reached_dcache_writeback_all,
        "launched VSH worker did not reach pinned "
        "sceKernelDcacheWritebackAll frontier");

  resume_from_import(main, 0U);
  const auto after_dcache_writeback_all =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_dcache_writeback_all_library = linked_boundary.library();
  const auto reached_ge_list_enqueue =
      after_dcache_writeback_all.reason ==
          pc::StopReason::InstructionBoundary &&
      after_dcache_writeback_all.instructions == 5U &&
      after_dcache_writeback_all_library != nullptr &&
      after_dcache_writeback_all_library->name == "sceGe_user" &&
      linked_boundary.function_index() == 1U &&
      linked_boundary.function_nid() == 0xab49e76aU &&
      main.pc == 0x08842ef0U &&
      main.read_gpr(31U) == 0x08817e68U &&
      main.read_gpr(4U) == 0x088597a8U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xffffffffU && main.read_gpr(7U) == 0U;
  check(reached_ge_list_enqueue,
        "serviced sceKernelDcacheWritebackAll probe did not reach pinned "
        "sceGeListEnQueue frontier");
  service_ge_list_enqueue(main);
  const auto after_ge_list_enqueue =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_ge_list_enqueue_library = linked_boundary.library();
  const auto reached_ge_list_sync =
      after_ge_list_enqueue.reason == pc::StopReason::InstructionBoundary &&
      after_ge_list_enqueue.instructions == 3U &&
      after_ge_list_enqueue_library != nullptr &&
      after_ge_list_enqueue_library->name == "sceGe_user" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0x03444eb4U &&
      main.pc == 0x08842ee8U &&
      main.read_gpr(31U) == 0x08817e74U &&
      main.read_gpr(4U) == kHarnessGeListId && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xffffffffU && main.read_gpr(7U) == 0U;
  check(reached_ge_list_sync,
        "serviced sceGeListEnQueue probe did not reach pinned "
        "sceGeListSync frontier");

  service_ge_list_sync(main);
  const auto after_ge_list_sync =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_ge_list_sync_library = linked_boundary.library();
  const auto reached_ge_draw_sync =
      after_ge_list_sync.reason == pc::StopReason::InstructionBoundary &&
      after_ge_list_sync.instructions == 2U &&
      after_ge_list_sync_library != nullptr &&
      after_ge_list_sync_library->name == "sceGe_user" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0xb287bd61U &&
      main.pc == 0x08842ef8U &&
      main.read_gpr(31U) == 0x08817e7cU &&
      main.read_gpr(4U) == 0U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xffffffffU && main.read_gpr(7U) == 0U;
  check(reached_ge_draw_sync,
        "serviced sceGeListSync probe did not reach pinned "
        "sceGeDrawSync frontier");

  service_ge_draw_sync(main);
  const auto after_ge_draw_sync =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_ge_draw_sync_library = linked_boundary.library();
  const auto reached_common_util_config_query =
      after_ge_draw_sync.reason == pc::StopReason::InstructionBoundary &&
      after_ge_draw_sync.instructions == 27U &&
      after_ge_draw_sync_library != nullptr &&
      after_ge_draw_sync_library->name == "sceVshCommonUtil" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0x2058ceaaU &&
      main.pc == 0x08843c20U &&
      main.read_gpr(31U) == 0x08817eccU &&
      main.read_gpr(4U) == 0x09feeef0U &&
      main.read_gpr(5U) == 0x08847f58U &&
      main.read_gpr(6U) == 0xffffffffU && main.read_gpr(7U) == 0U &&
      read_guest_string(*memory, main, main.read_gpr(5U)) == "/CONFIG/SYSTEM";
  check(reached_common_util_config_query,
        "serviced sceGeDrawSync probe did not reach pinned "
        "sceVshCommonUtil config query frontier");

  service_vsh_common_util_config_query(main);
  const auto after_common_util_config_query =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_common_util_config_query_library =
      linked_boundary.library();
  const auto reached_common_util_exh_mode =
      after_common_util_config_query.reason ==
          pc::StopReason::InstructionBoundary &&
      after_common_util_config_query.instructions == 5U &&
      after_common_util_config_query_library != nullptr &&
      after_common_util_config_query_library->name == "sceVshCommonUtil" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x34826464U &&
      main.pc == 0x08843c30U &&
      main.read_gpr(31U) == 0x08817ee0U &&
      main.read_gpr(4U) == 0x09feeef0U &&
      main.read_gpr(5U) == 0x08847f68U &&
      main.read_gpr(6U) == 0x09feefa0U && main.read_gpr(7U) == 0U &&
      read_guest_string(*memory, main, main.read_gpr(5U)) == "exh_mode";
  check(reached_common_util_exh_mode,
        "serviced sceVshCommonUtil config query probe did not reach pinned "
        "exh_mode config read frontier");

  service_vsh_common_util_int_config_read(*memory, main, 0U);
  const auto after_common_util_exh_mode =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_common_util_exh_mode_library = linked_boundary.library();
  const auto reached_common_util_config_close =
      after_common_util_exh_mode.reason == pc::StopReason::InstructionBoundary &&
      after_common_util_exh_mode.instructions == 5U &&
      after_common_util_exh_mode_library != nullptr &&
      after_common_util_exh_mode_library->name == "sceVshCommonUtil" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x1d7e0b27U &&
      main.pc == 0x08843c18U &&
      main.read_gpr(31U) == 0x08817ef4U &&
      main.read_gpr(4U) == 0x09feeef0U &&
      main.read_gpr(5U) == 0x08847f68U &&
      main.read_gpr(6U) == 0x09feefa0U && main.read_gpr(7U) == 0U &&
      read_guest_string(*memory, main, main.read_gpr(5U)) == "exh_mode";
  check(reached_common_util_config_close,
        "serviced sceVshCommonUtil exh_mode probe did not reach pinned "
        "config close frontier");

  service_vsh_common_util_config_close(main);
  const auto after_common_util_config_close =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_common_util_config_close_library =
      linked_boundary.library();
  const auto reached_ctrl_peek =
      after_common_util_config_close.reason ==
          pc::StopReason::InstructionBoundary &&
      after_common_util_config_close.instructions == 3U &&
      after_common_util_config_close_library != nullptr &&
      after_common_util_config_close_library->name == "sceCtrl" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0x3a622550U &&
      main.pc == 0x08842ed8U &&
      main.read_gpr(31U) == 0x08817f00U &&
      main.read_gpr(4U) == 0x09feef10U && main.read_gpr(5U) == 1U &&
      main.read_gpr(6U) == 0x09feefa0U && main.read_gpr(7U) == 0U;
  check(reached_ctrl_peek,
        "serviced sceVshCommonUtil config close probe did not reach pinned "
        "sceCtrlPeekBufferPositive frontier");

  service_ctrl_peek_buffer_positive(*memory, main);
  const auto after_ctrl_peek =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_ctrl_peek_library = linked_boundary.library();
  const auto reached_worker_vshbridge =
      after_ctrl_peek.reason == pc::StopReason::InstructionBoundary &&
      after_ctrl_peek.instructions == 13U &&
      after_ctrl_peek_library != nullptr &&
      after_ctrl_peek_library->name == "sceVshBridge" &&
      linked_boundary.function_index() == 7U &&
      linked_boundary.function_nid() == 0x21c243feU &&
      main.pc == 0x08843970U &&
      main.read_gpr(31U) == 0x08817f34U &&
      main.read_gpr(4U) == 0x09feef10U && main.read_gpr(5U) == 1U &&
      main.read_gpr(6U) == 0x09feefa0U && main.read_gpr(7U) == 0U;
  check(reached_worker_vshbridge,
        "serviced sceCtrlPeekBufferPositive probe did not reach pinned "
        "worker sceVshBridge frontier");

  service_vshbridge_success(main);
  const auto after_worker_vshbridge =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_worker_vshbridge_library = linked_boundary.library();
  const auto reached_create_callback =
      after_worker_vshbridge.reason == pc::StopReason::InstructionBoundary &&
      after_worker_vshbridge.instructions == 14U &&
      after_worker_vshbridge_library != nullptr &&
      after_worker_vshbridge_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0xe81caf8fU &&
      main.pc == 0x08842e20U &&
      main.read_gpr(31U) == 0x08813ee8U &&
      main.read_gpr(4U) == 0x08847bccU &&
      main.read_gpr(5U) == 0x08813f4cU &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_create_callback,
        "serviced worker sceVshBridge probe did not reach pinned "
        "sceKernelCreateCallback frontier");

  service_callback_create(main, kHarnessCallbackUid);
  const auto after_create_callback =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_create_callback_library = linked_boundary.library();
  const auto reached_power_register_callback =
      after_create_callback.reason == pc::StopReason::InstructionBoundary &&
      after_create_callback.instructions == 8U &&
      after_create_callback_library != nullptr &&
      after_create_callback_library->name == "scePower" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0x04b7766eU &&
      main.pc == 0x088437d0U &&
      main.read_gpr(31U) == 0x08813f08U &&
      main.read_gpr(4U) == 0U &&
      main.read_gpr(5U) == kHarnessCallbackUid &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_power_register_callback,
        "serviced sceKernelCreateCallback probe did not reach pinned "
        "scePowerRegisterCallback frontier");

  service_power_register_callback(main);
  const auto after_power_register_callback =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_power_register_callback_library =
      linked_boundary.library();
  const auto reached_second_create_callback =
      after_power_register_callback.reason ==
          pc::StopReason::InstructionBoundary &&
      after_power_register_callback.instructions == 16U &&
      after_power_register_callback_library != nullptr &&
      after_power_register_callback_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0xe81caf8fU &&
      main.pc == 0x08842e20U &&
      main.read_gpr(31U) == 0x088148a4U &&
      main.read_gpr(4U) == 0x08847db8U &&
      main.read_gpr(5U) == 0x08814910U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_second_create_callback,
        "serviced scePowerRegisterCallback probe did not reach pinned "
        "second sceKernelCreateCallback frontier");

  service_callback_create(main, kHarnessSecondCallbackUid);
  const auto after_second_create_callback =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_second_create_callback_library = linked_boundary.library();
  const auto reached_rtc_register_callback =
      after_second_create_callback.reason ==
          pc::StopReason::InstructionBoundary &&
      after_second_create_callback.instructions == 7U &&
      after_second_create_callback_library != nullptr &&
      after_second_create_callback_library->name == "sceRtc" &&
      linked_boundary.function_index() == 8U &&
      linked_boundary.function_nid() == 0xfb3b18cdU &&
      main.pc == 0x088438a8U &&
      main.read_gpr(31U) == 0x088148c0U &&
      main.read_gpr(4U) == kHarnessSecondCallbackUid &&
      main.read_gpr(5U) == 0x08814910U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_rtc_register_callback,
        "serviced second sceKernelCreateCallback probe did not reach pinned "
        "sceRtcRegisterCallback frontier");

  service_rtc_register_callback(main);
  const auto after_rtc_register_callback =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_rtc_register_callback_library = linked_boundary.library();
  const auto reached_event_flag_create =
      after_rtc_register_callback.reason ==
          pc::StopReason::InstructionBoundary &&
      after_rtc_register_callback.instructions == 18U &&
      after_rtc_register_callback_library != nullptr &&
      after_rtc_register_callback_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 17U &&
      linked_boundary.function_nid() == 0x55c20a00U &&
      main.pc == 0x08842e90U &&
      main.read_gpr(31U) == 0x0883d9d8U &&
      main.read_gpr(4U) == 0x0884aab4U &&
      main.read_gpr(5U) == 0x200U &&
      main.read_gpr(6U) == 1U && main.read_gpr(7U) == 0U;
  check(reached_event_flag_create,
        "serviced sceRtcRegisterCallback probe did not reach pinned "
        "sceKernelCreateEventFlag frontier");

  service_event_flag_create(event_flags, main);
  const auto after_event_flag_create =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_event_flag_create_library = linked_boundary.library();
  const auto reached_third_create_callback =
      after_event_flag_create.reason ==
          pc::StopReason::InstructionBoundary &&
      after_event_flag_create.instructions == 7U &&
      after_event_flag_create_library != nullptr &&
      after_event_flag_create_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0xe81caf8fU &&
      main.pc == 0x08842e20U &&
      main.read_gpr(31U) == 0x0883d9f4U &&
      main.read_gpr(4U) == 0x0884aab4U &&
      main.read_gpr(5U) == 0x0883da5cU &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_third_create_callback,
        "serviced sceKernelCreateEventFlag probe did not reach pinned "
        "third sceKernelCreateCallback frontier");

  service_callback_create(main, kHarnessThirdCallbackUid);
  const auto after_third_create_callback =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_third_create_callback_library = linked_boundary.library();
  const auto reached_vshbridge_third_callback_register =
      after_third_create_callback.reason ==
          pc::StopReason::InstructionBoundary &&
      after_third_create_callback.instructions == 7U &&
      after_third_create_callback_library != nullptr &&
      after_third_create_callback_library->name == "sceVshBridge" &&
      linked_boundary.function_index() == 63U &&
      linked_boundary.function_nid() == 0xdb7c3d5aU &&
      main.pc == 0x08843b30U &&
      main.read_gpr(31U) == 0x0883da10U &&
      main.read_gpr(4U) == 1U &&
      main.read_gpr(5U) == kHarnessThirdCallbackUid &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_vshbridge_third_callback_register,
        "serviced third sceKernelCreateCallback probe did not reach pinned "
        "VshBridge callback register frontier");

  service_vshbridge_success(main);
  const auto after_vshbridge_third_callback_register =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vshbridge_third_callback_register_library =
      linked_boundary.library();
  const auto reached_vshbridge_worker_query =
      after_vshbridge_third_callback_register.reason ==
          pc::StopReason::InstructionBoundary &&
      after_vshbridge_third_callback_register.instructions == 24U &&
      after_vshbridge_third_callback_register_library != nullptr &&
      after_vshbridge_third_callback_register_library->name == "sceVshBridge" &&
      linked_boundary.function_index() == 56U &&
      linked_boundary.function_nid() == 0xc949966cU &&
      main.pc == 0x08843af8U &&
      main.read_gpr(31U) == 0x08817f88U &&
      main.read_gpr(4U) == 0x28U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_vshbridge_worker_query,
        "serviced VshBridge callback register probe did not reach pinned "
        "worker VshBridge query frontier");

  service_vshbridge_success(main);
  const auto after_vshbridge_worker_query =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vshbridge_worker_query_library = linked_boundary.library();
  const auto reached_vshbridge_output_query =
      after_vshbridge_worker_query.reason ==
          pc::StopReason::InstructionBoundary &&
      after_vshbridge_worker_query.instructions == 14U &&
      after_vshbridge_worker_query_library != nullptr &&
      after_vshbridge_worker_query_library->name == "sceVshBridge" &&
      linked_boundary.function_index() == 28U &&
      linked_boundary.function_nid() == 0x61001d64U &&
      main.pc == 0x08843a18U &&
      main.read_gpr(31U) == 0x088140a0U &&
      main.read_gpr(4U) == 0x09feeec0U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_vshbridge_output_query,
        "serviced worker VshBridge query probe did not reach pinned "
        "VshBridge output query frontier");
  service_vshbridge_ps_code(*memory, main);
  const auto after_vshbridge_output_query =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_vshbridge_output_query_library = linked_boundary.library();
  const auto reached_post_output_vshbridge =
      after_vshbridge_output_query.reason ==
          pc::StopReason::InstructionBoundary &&
      after_vshbridge_output_query.instructions == 22U &&
      after_vshbridge_output_query_library != nullptr &&
      after_vshbridge_output_query_library->name == "sceVshBridge" &&
      linked_boundary.function_index() == 7U &&
      linked_boundary.function_nid() == 0x21c243feU &&
      main.pc == 0x08843970U &&
      main.read_gpr(31U) == 0x08817f98U &&
      main.read_gpr(4U) == 0x08860000U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_post_output_vshbridge,
        "serviced VshBridge output query probe did not reach pinned "
        "post-output VshBridge frontier");

  service_vshbridge_success(main);
  const auto after_post_output_vshbridge =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_post_output_vshbridge_library = linked_boundary.library();
  const auto reached_common_util_output_query =
      after_post_output_vshbridge.reason ==
          pc::StopReason::InstructionBoundary &&
      after_post_output_vshbridge.instructions == 15U &&
      after_post_output_vshbridge_library != nullptr &&
      after_post_output_vshbridge_library->name == "sceVshCommonUtil" &&
      linked_boundary.function_index() == 16U &&
      linked_boundary.function_nid() == 0xa721b1d1U &&
      main.pc == 0x08843c88U &&
      main.read_gpr(31U) == 0x08818844U &&
      main.read_gpr(4U) == 0x09feee70U && main.read_gpr(5U) == 1U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U;
  check(reached_common_util_output_query,
        "serviced post-output VshBridge probe did not reach pinned "
        "sceVshCommonUtil output query frontier");

  service_vsh_common_util_u32_output_zero(*memory, main);
  const auto after_common_util_output_query =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_common_util_output_query_library =
      linked_boundary.library();
  const auto reached_flash1_registry_getstat =
      after_common_util_output_query.reason ==
          pc::StopReason::InstructionBoundary &&
      after_common_util_output_query.instructions == 4U &&
      after_common_util_output_query_library != nullptr &&
      after_common_util_output_query_library->name == "IoFileMgrForUser" &&
      linked_boundary.function_index() == 10U &&
      linked_boundary.function_nid() == 0xace946e8U &&
      main.pc == 0x08842d60U &&
      main.read_gpr(31U) == 0x08818854U &&
      main.read_gpr(4U) == 0x08848028U &&
      main.read_gpr(5U) == 0x09feee80U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0U &&
      read_guest_string(*memory, main, main.read_gpr(4U)) ==
          "flash1:/registry/init.dat";
  check(reached_flash1_registry_getstat,
        "serviced sceVshCommonUtil output query probe did not reach pinned "
        "flash1 registry sceIoGetstat frontier");

  service_io_missing(main);
  const auto after_flash1_registry_getstat =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_flash1_registry_getstat_library = linked_boundary.library();
  const auto reached_registry_fallback_memset =
      after_flash1_registry_getstat.reason ==
          pc::StopReason::InstructionBoundary &&
      after_flash1_registry_getstat.instructions == 26U &&
      after_flash1_registry_getstat_library != nullptr &&
      after_flash1_registry_getstat_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0xa089eca4U &&
      main.pc == 0x08842d90U &&
      main.read_gpr(31U) == 0x088073acU &&
      main.read_gpr(4U) == 0x09feed20U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x110U && main.read_gpr(7U) == 0U;
  check(reached_registry_fallback_memset,
        "serviced flash1 registry sceIoGetstat probe did not reach pinned "
        "registry fallback memset frontier");

  service_kernel_memset(*memory, main);
  const auto after_registry_fallback_memset =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_registry_fallback_memset_library =
      linked_boundary.library();
  const auto reached_registry_open =
      after_registry_fallback_memset.reason ==
          pc::StopReason::InstructionBoundary &&
      after_registry_fallback_memset.instructions == 247U &&
      after_registry_fallback_memset_library != nullptr &&
      after_registry_fallback_memset_library->name == "sceReg" &&
      linked_boundary.function_index() == 7U &&
      linked_boundary.function_nid() == 0x92e41280U &&
      main.pc == 0x08843848U &&
      main.read_gpr(31U) == 0x088073e0U &&
      main.read_gpr(4U) == 0x09feed20U && main.read_gpr(5U) == 2U &&
      main.read_gpr(6U) == 0x09feee30U && main.read_gpr(7U) == 0U;
  check(reached_registry_open,
        "serviced registry fallback memset probe did not reach pinned "
        "sceRegOpenRegistry frontier");

  service_registry_open(*memory, main);
  const auto after_registry_open =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_registry_open_library = linked_boundary.library();
  const auto reached_registry_category_open =
      after_registry_open.reason == pc::StopReason::InstructionBoundary &&
      after_registry_open.instructions == 9U &&
      after_registry_open_library != nullptr &&
      after_registry_open_library->name == "sceReg" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0x1d8a762eU &&
      main.pc == 0x08843828U &&
      main.read_gpr(31U) == 0x08807404U &&
      main.read_gpr(4U) == kHarnessRegistryHandle &&
      main.read_gpr(5U) == 0x088455f0U && main.read_gpr(6U) == 2U &&
      main.read_gpr(7U) == 0x09feee34U &&
      read_guest_string(*memory, main, main.read_gpr(5U)) == "/REGISTRY";
  check(reached_registry_category_open,
        "serviced sceRegOpenRegistry probe did not reach pinned "
        "sceRegOpenCategory frontier");

  service_registry_category_open(*memory, main);
  const auto after_registry_category_open =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_registry_category_open_library = linked_boundary.library();
  const auto reached_registry_category_version_info =
      after_registry_category_open.reason ==
          pc::StopReason::InstructionBoundary &&
      after_registry_category_open.instructions == 9U &&
      after_registry_category_open_library != nullptr &&
      after_registry_category_open_library->name == "sceReg" &&
      linked_boundary.function_index() == 8U &&
      linked_boundary.function_nid() == 0xc5768d02U &&
      main.pc == 0x08843850U &&
      main.read_gpr(31U) == 0x08807428U &&
      main.read_gpr(4U) == kHarnessRegistryCategoryHandle &&
      main.read_gpr(5U) == 0x08845b1cU &&
      main.read_gpr(6U) == 0x09feee38U &&
      main.read_gpr(7U) == 0x09feee3cU &&
      read_guest_string(*memory, main, main.read_gpr(5U)) ==
          "category_version";
  check(reached_registry_category_version_info,
        "serviced sceRegOpenCategory probe did not reach pinned "
        "category_version sceRegGetKeyInfoByName frontier");

  service_registry_category_version_info(*memory, main);
  const auto after_registry_category_version_info =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_registry_category_version_info_library =
      linked_boundary.library();
  const auto reached_registry_category_version_value =
      after_registry_category_version_info.reason ==
          pc::StopReason::InstructionBoundary &&
      after_registry_category_version_info.instructions == 13U &&
      after_registry_category_version_info_library != nullptr &&
      after_registry_category_version_info_library->name == "sceReg" &&
      linked_boundary.function_index() == 4U &&
      linked_boundary.function_nid() == 0x30be0259U &&
      main.pc == 0x08843830U &&
      main.read_gpr(31U) == 0x08807498U &&
      main.read_gpr(4U) == kHarnessRegistryCategoryHandle &&
      main.read_gpr(5U) == 0x08845b1cU &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U &&
      read_guest_string(*memory, main, main.read_gpr(5U)) ==
          "category_version";
  check(reached_registry_category_version_value,
        "serviced category_version key-info probe did not reach pinned "
        "sceRegGetKeyValueByName frontier");

  service_registry_category_version_value(*memory, main);
  const auto after_registry_category_version_value =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_registry_category_version_value_library =
      linked_boundary.library();
  const auto reached_registry_close_category =
      after_registry_category_version_value.reason ==
          pc::StopReason::InstructionBoundary &&
      after_registry_category_version_value.instructions == 4U &&
      after_registry_category_version_value_library != nullptr &&
      after_registry_category_version_value_library->name == "sceReg" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0x0cae832bU &&
      main.pc == 0x08843810U &&
      main.read_gpr(31U) == 0x088074a8U &&
      main.read_gpr(4U) == kHarnessRegistryCategoryHandle &&
      main.read_gpr(5U) == 0x08845b1cU &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U;
  check(reached_registry_close_category,
        "serviced category_version value probe did not reach pinned "
        "sceRegCloseCategory frontier");

  service_registry_success(main);
  const auto after_registry_close_category =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_registry_close_category_library = linked_boundary.library();
  const auto reached_registry_close =
      after_registry_close_category.reason ==
          pc::StopReason::InstructionBoundary &&
      after_registry_close_category.instructions == 6U &&
      after_registry_close_category_library != nullptr &&
      after_registry_close_category_library->name == "sceReg" &&
      linked_boundary.function_index() == 10U &&
      linked_boundary.function_nid() == 0xfa8a5739U &&
      main.pc == 0x08843860U &&
      main.read_gpr(31U) == 0x08807634U &&
      main.read_gpr(4U) == kHarnessRegistryHandle &&
      main.read_gpr(5U) == 0x08845b1cU &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U;
  check(reached_registry_close,
        "serviced registry close-category probe did not reach pinned "
        "sceRegCloseRegistry frontier");

  service_registry_success(main);
  const auto after_registry_close =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_registry_close_library = linked_boundary.library();
  const auto reached_common_util_registry_cleanup =
      after_registry_close.reason == pc::StopReason::InstructionBoundary &&
      after_registry_close.instructions == 20U &&
      after_registry_close_library != nullptr &&
      after_registry_close_library->name == "sceVshCommonUtil" &&
      linked_boundary.function_index() == 8U &&
      linked_boundary.function_nid() == 0x3ca4266aU &&
      main.pc == 0x08843c48U &&
      main.read_gpr(31U) == 0x08818894U &&
      main.read_gpr(4U) == 0x09feee70U &&
      main.read_gpr(5U) == 0x08845b1cU &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U;
  check(reached_common_util_registry_cleanup,
        "serviced registry close probe did not reach pinned "
        "sceVshCommonUtil registry cleanup frontier");

  service_vsh_common_util_config_query(main);
  const auto after_common_util_registry_cleanup =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_common_util_registry_cleanup_library =
      linked_boundary.library();
  const auto reached_post_registry_vshbridge =
      after_common_util_registry_cleanup.reason ==
          pc::StopReason::InstructionBoundary &&
      after_common_util_registry_cleanup.instructions == 26U &&
      after_common_util_registry_cleanup_library != nullptr &&
      after_common_util_registry_cleanup_library->name == "sceVshBridge" &&
      linked_boundary.function_index() == 7U &&
      linked_boundary.function_nid() == 0x21c243feU &&
      main.pc == 0x08843970U &&
      main.read_gpr(31U) == 0x08817fc8U &&
      main.read_gpr(4U) == 0xffffffffU &&
      main.read_gpr(5U) == 0x08845b1cU &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U;
  check(reached_post_registry_vshbridge,
        "serviced common-util registry cleanup probe did not reach pinned "
        "post-registry VshBridge frontier");

  service_vshbridge_success(main);
  const auto after_post_registry_vshbridge =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_post_registry_vshbridge_library =
      linked_boundary.library();
  const auto reached_post_registry_common_util_output_query =
      after_post_registry_vshbridge.reason ==
          pc::StopReason::InstructionBoundary &&
      after_post_registry_vshbridge.instructions == 18U &&
      after_post_registry_vshbridge_library != nullptr &&
      after_post_registry_vshbridge_library->name == "sceVshCommonUtil" &&
      linked_boundary.function_index() == 16U &&
      linked_boundary.function_nid() == 0xa721b1d1U &&
      main.pc == 0x08843c88U &&
      main.read_gpr(31U) == 0x088184ecU &&
      main.read_gpr(4U) == 0x09feee90U && main.read_gpr(5U) == 1U &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U;
  check(reached_post_registry_common_util_output_query,
        "serviced post-registry VshBridge probe did not reach pinned "
        "sceVshCommonUtil output query frontier");

  service_vsh_common_util_u32_output_zero(*memory, main);
  const auto after_post_registry_common_util_output_query =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_post_registry_common_util_output_query_library =
      linked_boundary.library();
  const auto reached_flash1_registry_mkdir =
      after_post_registry_common_util_output_query.reason ==
          pc::StopReason::InstructionBoundary &&
      after_post_registry_common_util_output_query.instructions == 4U &&
      after_post_registry_common_util_output_query_library != nullptr &&
      after_post_registry_common_util_output_query_library->name ==
          "IoFileMgrForUser" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0x06a70004U &&
      main.pc == 0x08842d10U &&
      main.read_gpr(31U) == 0x088184fcU &&
      main.read_gpr(4U) == 0x08848044U && main.read_gpr(5U) == 0xfffU &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U &&
      read_guest_string(*memory, main, main.read_gpr(4U)) ==
          "flash1:/registry";
  check(reached_flash1_registry_mkdir,
        "serviced post-registry common-util output probe did not reach pinned "
        "flash1 registry sceIoMkdir frontier");

  service_io_missing(main);
  const auto after_flash1_registry_mkdir =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_flash1_registry_mkdir_library = linked_boundary.library();
  const auto reached_second_flash1_registry_getstat =
      after_flash1_registry_mkdir.reason == pc::StopReason::InstructionBoundary &&
      after_flash1_registry_mkdir.instructions == 3U &&
      after_flash1_registry_mkdir_library != nullptr &&
      after_flash1_registry_mkdir_library->name == "IoFileMgrForUser" &&
      linked_boundary.function_index() == 10U &&
      linked_boundary.function_nid() == 0xace946e8U &&
      main.pc == 0x08842d60U &&
      main.read_gpr(31U) == 0x08818508U &&
      main.read_gpr(4U) == 0x08848028U &&
      main.read_gpr(5U) == 0x09feee30U &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U &&
      read_guest_string(*memory, main, main.read_gpr(4U)) ==
          "flash1:/registry/init.dat";
  check(reached_second_flash1_registry_getstat,
        "serviced flash1 registry mkdir-failed probe did not reach pinned "
        "second flash1 registry sceIoGetstat frontier");

  service_io_missing(main);
  const auto after_second_flash1_registry_getstat =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_second_flash1_registry_getstat_library =
      linked_boundary.library();
  const auto reached_second_common_util_registry_cleanup =
      after_second_flash1_registry_getstat.reason ==
          pc::StopReason::InstructionBoundary &&
      after_second_flash1_registry_getstat.instructions == 8U &&
      after_second_flash1_registry_getstat_library != nullptr &&
      after_second_flash1_registry_getstat_library->name ==
          "sceVshCommonUtil" &&
      linked_boundary.function_index() == 8U &&
      linked_boundary.function_nid() == 0x3ca4266aU &&
      main.pc == 0x08843c48U &&
      main.read_gpr(31U) == 0x08818528U &&
      main.read_gpr(4U) == 0x09feee90U &&
      main.read_gpr(5U) == 0x09feee30U &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U;
  check(reached_second_common_util_registry_cleanup,
        "serviced second flash1 registry getstat probe did not reach pinned "
        "second sceVshCommonUtil registry cleanup frontier");

  service_vsh_common_util_config_query(main);
  const auto after_second_common_util_registry_cleanup =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_second_common_util_registry_cleanup_library =
      linked_boundary.library();
  const auto reached_paf_vshbridge_status_query =
      after_second_common_util_registry_cleanup.reason ==
          pc::StopReason::InstructionBoundary &&
      after_second_common_util_registry_cleanup.instructions == 169U &&
      after_second_common_util_registry_cleanup_library != nullptr &&
      after_second_common_util_registry_cleanup_library->name ==
          "sceVshBridge" &&
      linked_boundary.function_index() == 6U &&
      linked_boundary.function_nid() == 0x3512f4bcU &&
      main.pc == 0x08a5bd2cU &&
      main.read_gpr(31U) == 0x089db79cU &&
      main.read_gpr(4U) == 0x09feef20U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x09feee40U && main.read_gpr(7U) == 4U;
  check(reached_paf_vshbridge_status_query,
        "serviced second common-util registry cleanup probe did not reach "
        "pinned PAF sceVshBridge status query frontier");

  service_vshbridge_u32_output_zero(*memory, main);
  const auto after_paf_vshbridge_status_query =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_vshbridge_status_query_library =
      linked_boundary.library();
  const auto reached_paf_post_vshbridge_suspend =
      after_paf_vshbridge_status_query.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_vshbridge_status_query.instructions == 119U &&
      after_paf_vshbridge_status_query_library != nullptr &&
      after_paf_vshbridge_status_query_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c0f0U &&
      main.read_gpr(4U) == 0U &&
      main.read_gpr(5U) == 0x009d0000U &&
      main.read_gpr(6U) == 0x08b00000U &&
      main.read_gpr(7U) == 0x009d0000U;
  check(reached_paf_post_vshbridge_suspend,
        "serviced PAF VshBridge status query probe did not reach pinned "
        "PAF CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_post_vshbridge_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_post_vshbridge_suspend_library =
      linked_boundary.library();
  const auto reached_paf_post_vshbridge_memset =
      after_paf_post_vshbridge_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_post_vshbridge_suspend.instructions == 38U &&
      after_paf_post_vshbridge_suspend_library != nullptr &&
      after_paf_post_vshbridge_suspend_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0xa089eca4U &&
      main.pc == 0x08a5b9a4U &&
      main.read_gpr(31U) == 0x08a3ab2cU &&
      main.read_gpr(4U) == 0x08a94ab4U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x380U && main.read_gpr(7U) == 0x08a94e34U;
  check(reached_paf_post_vshbridge_memset,
        "serviced PAF post-VshBridge CpuSuspendIntr probe did not reach "
        "pinned PAF sceKernelMemset frontier");

  service_kernel_memset(*memory, main);
  const auto after_paf_post_vshbridge_memset =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_post_vshbridge_memset_library =
      linked_boundary.library();
  const auto reached_paf_post_vshbridge_resume =
      after_paf_post_vshbridge_memset.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_post_vshbridge_memset.instructions == 760U &&
      after_paf_post_vshbridge_memset_library != nullptr &&
      after_paf_post_vshbridge_memset_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c13cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0xfffffc00U;
  check(reached_paf_post_vshbridge_resume,
        "serviced PAF post-VshBridge memset probe did not reach pinned "
        "PAF CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_post_vshbridge_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_post_vshbridge_resume_library =
      linked_boundary.library();
  const auto reached_paf_second_post_vshbridge_suspend =
      after_paf_post_vshbridge_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_post_vshbridge_resume.instructions == 35U &&
      after_paf_post_vshbridge_resume_library != nullptr &&
      after_paf_post_vshbridge_resume_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0x009cfc00U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x009cfc00U && main.read_gpr(7U) == 0xfffffc00U;
  check(reached_paf_second_post_vshbridge_suspend,
        "serviced PAF post-VshBridge resume probe did not reach pinned "
        "second PAF CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_second_post_vshbridge_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_post_vshbridge_suspend_library =
      linked_boundary.library();
  const auto reached_paf_second_post_vshbridge_resume =
      after_paf_second_post_vshbridge_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_post_vshbridge_suspend.instructions == 73U &&
      after_paf_second_post_vshbridge_suspend_library != nullptr &&
      after_paf_second_post_vshbridge_suspend_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x009cfc00U && main.read_gpr(7U) == 0U;
  check(reached_paf_second_post_vshbridge_resume,
        "serviced second PAF post-VshBridge CpuSuspendIntr probe did not "
        "reach pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_second_post_vshbridge_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_post_vshbridge_resume_library =
      linked_boundary.library();
  const auto reached_paf_third_post_vshbridge_suspend =
      after_paf_second_post_vshbridge_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_post_vshbridge_resume.instructions == 29U &&
      after_paf_second_post_vshbridge_resume_library != nullptr &&
      after_paf_second_post_vshbridge_resume_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0x80U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x80U && main.read_gpr(7U) == 0U;
  check(reached_paf_third_post_vshbridge_suspend,
        "serviced second PAF post-VshBridge CpuResumeIntr probe did not "
        "reach pinned third PAF CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_third_post_vshbridge_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_third_post_vshbridge_suspend_library =
      linked_boundary.library();
  const auto reached_paf_third_post_vshbridge_resume =
      after_paf_third_post_vshbridge_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_third_post_vshbridge_suspend.instructions == 73U &&
      after_paf_third_post_vshbridge_suspend_library != nullptr &&
      after_paf_third_post_vshbridge_suspend_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x80U && main.read_gpr(7U) == 0U;
  check(reached_paf_third_post_vshbridge_resume,
        "serviced third PAF post-VshBridge CpuSuspendIntr probe did not "
        "reach pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_third_post_vshbridge_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_third_post_vshbridge_resume_library =
      linked_boundary.library();
  const auto reached_paf_fourth_post_vshbridge_suspend =
      after_paf_third_post_vshbridge_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_third_post_vshbridge_resume.instructions == 26U &&
      after_paf_third_post_vshbridge_resume_library != nullptr &&
      after_paf_third_post_vshbridge_resume_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c3b4U &&
      main.read_gpr(4U) == 0x08b00010U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x08b00010U && main.read_gpr(7U) == 0U;
  check(reached_paf_fourth_post_vshbridge_suspend,
        "serviced third PAF post-VshBridge CpuResumeIntr probe did not "
        "reach pinned fourth PAF CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_fourth_post_vshbridge_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_fourth_post_vshbridge_suspend_library =
      linked_boundary.library();
  const auto reached_paf_fourth_post_vshbridge_resume =
      after_paf_fourth_post_vshbridge_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_fourth_post_vshbridge_suspend.instructions == 62U &&
      after_paf_fourth_post_vshbridge_suspend_library != nullptr &&
      after_paf_fourth_post_vshbridge_suspend_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c3e0U &&
      main.read_gpr(4U) == 1U &&
      main.read_gpr(5U) == 0x08a94af0U &&
      main.read_gpr(6U) == 0x08b00008U &&
      main.read_gpr(7U) == 0x009cfc10U;
  check(reached_paf_fourth_post_vshbridge_resume,
        "serviced fourth PAF post-VshBridge CpuSuspendIntr probe did not "
        "reach pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_fourth_post_vshbridge_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_fourth_post_vshbridge_resume_library =
      linked_boundary.library();
  const auto reached_paf_fifth_post_vshbridge_suspend =
      after_paf_fourth_post_vshbridge_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_fourth_post_vshbridge_resume.instructions == 32U &&
      after_paf_fourth_post_vshbridge_resume_library != nullptr &&
      after_paf_fourth_post_vshbridge_resume_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0xa4U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xa4U && main.read_gpr(7U) == 0x009cfc10U;
  check(reached_paf_fifth_post_vshbridge_suspend,
        "serviced fourth PAF post-VshBridge CpuResumeIntr probe did not "
        "reach pinned fifth PAF CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_fifth_post_vshbridge_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_fifth_post_vshbridge_suspend_library =
      linked_boundary.library();
  const auto reached_paf_fifth_post_vshbridge_resume =
      after_paf_fifth_post_vshbridge_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_fifth_post_vshbridge_suspend.instructions == 726U &&
      after_paf_fifth_post_vshbridge_suspend_library != nullptr &&
      after_paf_fifth_post_vshbridge_suspend_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xa4U && main.read_gpr(7U) == 0U;
  check(reached_paf_fifth_post_vshbridge_resume,
        "serviced fifth PAF post-VshBridge CpuSuspendIntr probe did not "
        "reach pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_fifth_post_vshbridge_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_fifth_post_vshbridge_resume_library =
      linked_boundary.library();
  const auto reached_paf_event_flag_create =
      after_paf_fifth_post_vshbridge_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_fifth_post_vshbridge_resume.instructions == 53U &&
      after_paf_fifth_post_vshbridge_resume_library != nullptr &&
      after_paf_fifth_post_vshbridge_resume_library->name ==
          "ThreadManForUser" &&
      linked_boundary.function_index() == 20U &&
      linked_boundary.function_nid() == 0x55c20a00U &&
      main.pc == 0x08a5baa4U &&
      main.read_gpr(31U) == 0x08a2f56cU &&
      main.read_gpr(4U) == 0x08a5fe48U &&
      main.read_gpr(5U) == 0x200U && main.read_gpr(6U) == 3U &&
      main.read_gpr(7U) == 0U;
  check(reached_paf_event_flag_create,
        "serviced fifth PAF post-VshBridge CpuResumeIntr probe did not reach "
        "pinned PAF sceKernelCreateEventFlag frontier");

  service_event_flag_create(event_flags, main, kHarnessPafEventFlagUid);
  const auto after_paf_event_flag_create =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_event_flag_create_library = linked_boundary.library();
  const auto reached_paf_post_event_flag_suspend =
      after_paf_event_flag_create.reason == pc::StopReason::InstructionBoundary &&
      after_paf_event_flag_create.instructions == 156U &&
      after_paf_event_flag_create_library != nullptr &&
      after_paf_event_flag_create_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0x10U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x10U && main.read_gpr(7U) == 0U;
  check(reached_paf_post_event_flag_suspend,
        "serviced PAF event flag create probe did not reach pinned "
        "PAF post-event-flag CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_post_event_flag_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_post_event_flag_suspend_library =
      linked_boundary.library();
  const auto reached_paf_post_event_flag_resume =
      after_paf_post_event_flag_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_post_event_flag_suspend.instructions == 733U &&
      after_paf_post_event_flag_suspend_library != nullptr &&
      after_paf_post_event_flag_suspend_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x10U && main.read_gpr(7U) == 0U;
  check(reached_paf_post_event_flag_resume,
        "serviced PAF post-event-flag CpuSuspendIntr probe did not reach "
        "pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_post_event_flag_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_post_event_flag_resume_library =
      linked_boundary.library();
  const auto reached_paf_sema_create =
      after_paf_post_event_flag_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_post_event_flag_resume.instructions == 52U &&
      after_paf_post_event_flag_resume_library != nullptr &&
      after_paf_post_event_flag_resume_library->name == "ThreadManForUser" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0xd6da4ba1U &&
      main.pc == 0x08a5ba1cU &&
      main.read_gpr(31U) == 0x089cf97cU &&
      main.read_gpr(4U) == 0x08a5f8c8U &&
      main.read_gpr(5U) == 0x100U && main.read_gpr(6U) == 1U &&
      main.read_gpr(7U) == 1U;
  check(reached_paf_sema_create,
        "serviced PAF post-event-flag CpuResumeIntr probe did not reach "
        "pinned PAF sceKernelCreateSema frontier");

  service_sema_create(main);
  const auto after_paf_sema_create =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_sema_create_library = linked_boundary.library();
  const auto reached_paf_lwmutex_lock =
      after_paf_sema_create.reason == pc::StopReason::InstructionBoundary &&
      after_paf_sema_create.instructions == 41U &&
      after_paf_sema_create_library != nullptr &&
      after_paf_sema_create_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 1U &&
      linked_boundary.function_nid() == 0xbea46419U &&
      main.pc == 0x08a5b9acU &&
      main.read_gpr(31U) == 0x08a4c248U &&
      main.read_gpr(4U) == 0x08a907dcU && main.read_gpr(5U) == 1U;
  check(reached_paf_lwmutex_lock,
        "serviced PAF sceKernelCreateSema probe did not reach pinned "
        "PAF sceKernelLockLwMutex frontier");

  service_lwmutex_success(main);
  const auto after_paf_lwmutex_lock =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_lwmutex_lock_library = linked_boundary.library();
  const auto reached_paf_lwmutex_unlock =
      after_paf_lwmutex_lock.reason == pc::StopReason::InstructionBoundary &&
      after_paf_lwmutex_lock.instructions == 29U &&
      after_paf_lwmutex_lock_library != nullptr &&
      after_paf_lwmutex_lock_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0x15b6446bU &&
      main.pc == 0x08a5b9bcU &&
      main.read_gpr(31U) == 0x08a4c268U &&
      main.read_gpr(4U) == 0x08a907dcU && main.read_gpr(5U) == 1U;
  check(reached_paf_lwmutex_unlock,
        "serviced PAF sceKernelLockLwMutex probe did not reach pinned "
        "PAF sceKernelUnlockLwMutex frontier");

  service_lwmutex_success(main);
  const auto after_paf_lwmutex_unlock =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_lwmutex_unlock_library = linked_boundary.library();
  const auto reached_paf_post_lwmutex_suspend =
      after_paf_lwmutex_unlock.reason == pc::StopReason::InstructionBoundary &&
      after_paf_lwmutex_unlock.instructions == 61U &&
      after_paf_lwmutex_unlock_library != nullptr &&
      after_paf_lwmutex_unlock_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c454U &&
      main.read_gpr(4U) == 0x10U && main.read_gpr(5U) == 0x100000U &&
      main.read_gpr(6U) == 0x10U && main.read_gpr(7U) == 0x100000U;
  check(reached_paf_post_lwmutex_suspend,
        "serviced PAF sceKernelUnlockLwMutex probe did not reach pinned "
        "PAF post-LwMutex CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_post_lwmutex_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_post_lwmutex_suspend_library =
      linked_boundary.library();
  const auto reached_paf_post_lwmutex_resume =
      after_paf_post_lwmutex_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_post_lwmutex_suspend.instructions == 404U &&
      after_paf_post_lwmutex_suspend_library != nullptr &&
      after_paf_post_lwmutex_suspend_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c4a4U &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x100000U && main.read_gpr(7U) == 0U;
  check(reached_paf_post_lwmutex_resume,
        "serviced PAF post-LwMutex CpuSuspendIntr probe did not reach pinned "
        "PAF post-LwMutex CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_post_lwmutex_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_post_lwmutex_resume_library =
      linked_boundary.library();
  const auto reached_paf_second_post_lwmutex_suspend =
      after_paf_post_lwmutex_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_post_lwmutex_resume.instructions == 50U &&
      after_paf_post_lwmutex_resume_library != nullptr &&
      after_paf_post_lwmutex_resume_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0x3cU && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x3cU && main.read_gpr(7U) == 0U;
  check(reached_paf_second_post_lwmutex_suspend,
        "serviced PAF post-LwMutex CpuResumeIntr probe did not reach pinned "
        "second PAF post-LwMutex CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_second_post_lwmutex_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_post_lwmutex_suspend_library =
      linked_boundary.library();
  const auto reached_paf_second_post_lwmutex_resume =
      after_paf_second_post_lwmutex_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_post_lwmutex_suspend.instructions == 733U &&
      after_paf_second_post_lwmutex_suspend_library != nullptr &&
      after_paf_second_post_lwmutex_suspend_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x3cU && main.read_gpr(7U) == 0U;
  check(reached_paf_second_post_lwmutex_resume,
        "serviced second PAF post-LwMutex CpuSuspendIntr probe did not reach "
        "pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_second_post_lwmutex_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_post_lwmutex_resume_library =
      linked_boundary.library();
  const auto reached_paf_second_lwmutex_create =
      after_paf_second_post_lwmutex_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_post_lwmutex_resume.instructions == 50U &&
      after_paf_second_post_lwmutex_resume_library != nullptr &&
      after_paf_second_post_lwmutex_resume_library->name ==
          "ThreadManForUser" &&
      linked_boundary.function_index() == 31U &&
      linked_boundary.function_nid() == 0x19cff145U &&
      main.pc == 0x08a5bafcU &&
      main.read_gpr(31U) == 0x08a33d8cU &&
      main.read_gpr(4U) == 0x08b000fcU &&
      main.read_gpr(5U) == 0x08a5fe90U &&
      main.read_gpr(6U) == 0x100U && main.read_gpr(7U) == 0U;
  check(reached_paf_second_lwmutex_create,
        "serviced second PAF post-LwMutex CpuResumeIntr probe did not reach "
        "pinned second PAF sceKernelCreateLwMutex frontier");

  service_lwmutex_create(*memory, main);
  const auto after_paf_second_lwmutex_create =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_lwmutex_create_library =
      linked_boundary.library();
  const auto reached_paf_after_second_lwmutex_suspend =
      after_paf_second_lwmutex_create.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_lwmutex_create.instructions == 21U &&
      after_paf_second_lwmutex_create_library != nullptr &&
      after_paf_second_lwmutex_create_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c0f0U &&
      main.read_gpr(4U) == 0U &&
      main.read_gpr(5U) == 0x100000U &&
      main.read_gpr(6U) == 0x093cfc00U && main.read_gpr(7U) == 0U;
  check(reached_paf_after_second_lwmutex_suspend,
        "serviced second PAF sceKernelCreateLwMutex probe did not reach "
        "pinned PAF after-second-LwMutex CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_after_second_lwmutex_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_after_second_lwmutex_suspend_library =
      linked_boundary.library();
  const auto reached_paf_after_second_lwmutex_memset =
      after_paf_after_second_lwmutex_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_after_second_lwmutex_suspend.instructions == 46U &&
      after_paf_after_second_lwmutex_suspend_library != nullptr &&
      after_paf_after_second_lwmutex_suspend_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0xa089eca4U &&
      main.pc == 0x08a5b9a4U &&
      main.read_gpr(31U) == 0x08a3ab2cU &&
      main.read_gpr(4U) == 0x08a94e34U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x380U && main.read_gpr(7U) == 0x08a951b4U;
  check(reached_paf_after_second_lwmutex_memset,
        "serviced PAF after-second-LwMutex CpuSuspendIntr probe did not reach "
        "pinned PAF after-second-LwMutex sceKernelMemset frontier");

  service_kernel_memset(*memory, main);
  const auto after_paf_after_second_lwmutex_memset =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_after_second_lwmutex_memset_library =
      linked_boundary.library();
  const auto reached_paf_after_second_lwmutex_resume =
      after_paf_after_second_lwmutex_memset.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_after_second_lwmutex_memset.instructions == 760U &&
      after_paf_after_second_lwmutex_memset_library != nullptr &&
      after_paf_after_second_lwmutex_memset_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c13cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0U && main.read_gpr(7U) == 0xfffffc00U;
  check(reached_paf_after_second_lwmutex_resume,
        "serviced PAF after-second-LwMutex sceKernelMemset probe did not "
        "reach pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_after_second_lwmutex_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_after_second_lwmutex_resume_library =
      linked_boundary.library();
  const auto reached_paf_third_post_lwmutex_suspend =
      after_paf_after_second_lwmutex_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_after_second_lwmutex_resume.instructions == 89U &&
      after_paf_after_second_lwmutex_resume_library != nullptr &&
      after_paf_after_second_lwmutex_resume_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0xaU && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xaU && main.read_gpr(7U) == 0xfffffc00U;
  check(reached_paf_third_post_lwmutex_suspend,
        "serviced PAF after-second-LwMutex CpuResumeIntr probe did not reach "
        "pinned third PAF post-LwMutex CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_third_post_lwmutex_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_third_post_lwmutex_suspend_library =
      linked_boundary.library();
  const auto reached_paf_third_post_lwmutex_resume =
      after_paf_third_post_lwmutex_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_third_post_lwmutex_suspend.instructions == 733U &&
      after_paf_third_post_lwmutex_suspend_library != nullptr &&
      after_paf_third_post_lwmutex_suspend_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xaU && main.read_gpr(7U) == 0U;
  check(reached_paf_third_post_lwmutex_resume,
        "serviced third PAF post-LwMutex CpuSuspendIntr probe did not reach "
        "pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_third_post_lwmutex_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_third_post_lwmutex_resume_library =
      linked_boundary.library();
  const auto reached_paf_second_lwmutex_lock =
      after_paf_third_post_lwmutex_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_third_post_lwmutex_resume.instructions == 93U &&
      after_paf_third_post_lwmutex_resume_library != nullptr &&
      after_paf_third_post_lwmutex_resume_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 1U &&
      linked_boundary.function_nid() == 0xbea46419U &&
      main.pc == 0x08a5b9acU &&
      main.read_gpr(31U) == 0x08a4c248U &&
      main.read_gpr(4U) == 0x08a90794U && main.read_gpr(5U) == 1U;
  check(reached_paf_second_lwmutex_lock,
        "serviced third PAF post-LwMutex CpuResumeIntr probe did not reach "
        "pinned second PAF sceKernelLockLwMutex frontier");

  service_lwmutex_success(main);
  const auto after_paf_second_lwmutex_lock =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_lwmutex_lock_library = linked_boundary.library();
  const auto reached_paf_second_lwmutex_post_lock_suspend =
      after_paf_second_lwmutex_lock.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_lwmutex_lock.instructions == 43U &&
      after_paf_second_lwmutex_lock_library != nullptr &&
      after_paf_second_lwmutex_lock_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 2U &&
      linked_boundary.function_nid() == 0x092968f4U &&
      main.pc == 0x08a5b9b4U &&
      main.read_gpr(31U) == 0x08a3c1c0U &&
      main.read_gpr(4U) == 0xcU && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xcU && main.read_gpr(7U) == 0U;
  check(reached_paf_second_lwmutex_post_lock_suspend,
        "serviced second PAF sceKernelLockLwMutex probe did not reach pinned "
        "second PAF LwMutex post-lock CpuSuspendIntr frontier");

  service_cpu_suspend_intr(main);
  const auto after_paf_second_lwmutex_post_lock_suspend =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_lwmutex_post_lock_suspend_library =
      linked_boundary.library();
  const auto reached_paf_second_lwmutex_post_lock_resume =
      after_paf_second_lwmutex_post_lock_suspend.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_lwmutex_post_lock_suspend.instructions == 73U &&
      after_paf_second_lwmutex_post_lock_suspend_library != nullptr &&
      after_paf_second_lwmutex_post_lock_suspend_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0x5f10d406U &&
      main.pc == 0x08a5b9ccU &&
      main.read_gpr(31U) == 0x08a3c20cU &&
      main.read_gpr(4U) == 1U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0xcU && main.read_gpr(7U) == 0U;
  check(reached_paf_second_lwmutex_post_lock_resume,
        "serviced second PAF LwMutex post-lock CpuSuspendIntr probe did not "
        "reach pinned CpuResumeIntr frontier");

  service_registry_success(main);
  const auto after_paf_second_lwmutex_post_lock_resume =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_lwmutex_post_lock_resume_library =
      linked_boundary.library();
  const auto reached_paf_second_lwmutex_unlock =
      after_paf_second_lwmutex_post_lock_resume.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_lwmutex_post_lock_resume.instructions == 47U &&
      after_paf_second_lwmutex_post_lock_resume_library != nullptr &&
      after_paf_second_lwmutex_post_lock_resume_library->name ==
          "Kernel_Library" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0x15b6446bU &&
      main.pc == 0x08a5b9bcU &&
      main.read_gpr(31U) == 0x08a4c268U &&
      main.read_gpr(4U) == 0x08a90794U && main.read_gpr(5U) == 1U;
  check(reached_paf_second_lwmutex_unlock,
        "serviced second PAF LwMutex post-lock CpuResumeIntr probe did not "
        "reach pinned second PAF sceKernelUnlockLwMutex frontier");

  service_lwmutex_success(main);
  const auto after_paf_second_lwmutex_unlock =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();

  struct ExpectedBoundary final {
    const char* library;
    std::size_t index;
    std::uint32_t nid;
    std::uint64_t instructions;
    std::uint32_t pc;
    std::uint32_t ra;
    std::uint32_t a0;
    std::uint32_t a1;
    std::uint32_t a2;
    std::uint32_t a3;
  };
  const auto expect_boundary = [&](const pc::RunSummary& summary,
                                   const ExpectedBoundary& expected,
                                   const char* const message) {
    const auto* library = linked_boundary.library();
    check(summary.reason == pc::StopReason::InstructionBoundary &&
              summary.instructions == expected.instructions &&
              library != nullptr && library->name == expected.library &&
              linked_boundary.function_index() == expected.index &&
              linked_boundary.function_nid() == expected.nid &&
              main.pc == expected.pc &&
              main.read_gpr(31U) == expected.ra &&
              main.read_gpr(4U) == expected.a0 &&
              main.read_gpr(5U) == expected.a1 &&
              main.read_gpr(6U) == expected.a2 &&
              main.read_gpr(7U) == expected.a3,
          message);
  };
  const auto service_expected_boundary = [&](
                                             const ExpectedBoundary& expected) {
    if (std::string_view(expected.library) == "Kernel_Library" &&
        expected.nid == 0x092968f4U) {
      service_cpu_suspend_intr(main);
    } else if (std::string_view(expected.library) == "Kernel_Library" &&
               expected.nid == 0x5f10d406U) {
      service_registry_success(main);
    } else if (std::string_view(expected.library) == "Kernel_Library" &&
               expected.nid == 0xa089eca4U) {
      service_kernel_memset(*memory, main);
    } else if (std::string_view(expected.library) == "ThreadManForUser" &&
               expected.nid == 0x19cff145U) {
      service_lwmutex_create(*memory, main);
    } else {
      throw std::runtime_error("unexpected expected-boundary service");
    }
  };

  const std::array<ExpectedBoundary, 13U> paf_registry_setup_prefix{{
      {"Kernel_Library", 2U, 0x092968f4U, 46U, 0x08a5b9b4U, 0x08a3c1c0U,
       0x24U, 0U, 0x24U, 0U},
      {"Kernel_Library", 5U, 0x5f10d406U, 733U, 0x08a5b9ccU, 0x08a3c20cU,
       1U, 0U, 0x24U, 0U},
      {"ThreadManForUser", 31U, 0x19cff145U, 28U, 0x08a5bafcU, 0x08950460U,
       0x08b00134U, 0x08a5eba8U, 0x100U, 0U},
      {"Kernel_Library", 2U, 0x092968f4U, 268U, 0x08a5b9b4U, 0x08a3c454U,
       0x10U, 0x80000U, 0x10U, 0x80000U},
      {"Kernel_Library", 5U, 0x5f10d406U, 452U, 0x08a5b9ccU, 0x08a3c4a4U,
       1U, 0U, 0x80000U, 0U},
      {"Kernel_Library", 2U, 0x092968f4U, 37U, 0x08a5b9b4U, 0x08a3c0f0U,
       0U, 0x80000U, 0x0934fb00U, 0U},
      {"Kernel_Library", 0U, 0xa089eca4U, 54U, 0x08a5b9a4U, 0x08a3ab2cU,
       0x08a951b4U, 0U, 0x380U, 0x08a95534U},
      {"Kernel_Library", 5U, 0x5f10d406U, 760U, 0x08a5b9ccU, 0x08a3c13cU,
       1U, 0U, 0U, 0xfffffc00U},
      {"Kernel_Library", 2U, 0x092968f4U, 57U, 0x08a5b9b4U, 0x08a3c1c0U,
       0x54U, 0U, 0x54U, 0xfffffc00U},
      {"Kernel_Library", 5U, 0x5f10d406U, 73U, 0x08a5b9ccU, 0x08a3c20cU,
       1U, 0U, 0x54U, 0U},
      {"Kernel_Library", 2U, 0x092968f4U, 51U, 0x08a5b9b4U, 0x08a3c1c0U,
       0xe6cU, 0U, 0xe6cU, 0U},
      {"Kernel_Library", 5U, 0x5f10d406U, 73U, 0x08a5b9ccU, 0x08a3c20cU,
       1U, 0U, 0xe6cU, 0U},
      {"Kernel_Library", 0U, 0xa089eca4U, 2260U, 0x08a5b9a4U, 0x089d7a6cU,
       0x09fee8d0U, 0U, 0x110U, 0x09feee74U},
  }};
  auto paf_registry_setup_summary = after_paf_second_lwmutex_unlock;
  for (const auto& expected : paf_registry_setup_prefix) {
    expect_boundary(paf_registry_setup_summary, expected,
                    "PAF registry setup prefix drifted before registry open");
    service_expected_boundary(expected);
    paf_registry_setup_summary =
        scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                      pc::InstructionTiming{}, nullptr, &linked_boundary);
    capture_latched_bmp();
  }
  const auto* paf_registry_open_library = linked_boundary.library();
  const auto reached_paf_registry_open =
      paf_registry_setup_summary.reason == pc::StopReason::InstructionBoundary &&
      paf_registry_setup_summary.instructions == 27U &&
      paf_registry_open_library != nullptr &&
      paf_registry_open_library->name == "sceReg" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0x92e41280U &&
      main.pc == 0x08a5bcccU &&
      main.read_gpr(31U) == 0x089d7aa0U &&
      main.read_gpr(4U) == 0x09fee8d0U && main.read_gpr(5U) == 2U &&
      main.read_gpr(6U) == 0x09feee20U &&
      main.read_gpr(7U) == 0x09feee74U;
  check(reached_paf_registry_open,
        "serviced PAF registry setup prefix did not reach pinned "
        "PAF sceRegOpenRegistry frontier");

  service_registry_open(*memory, main);
  const auto after_paf_registry_open =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_registry_open_library = linked_boundary.library();
  const auto reached_paf_registry_category_memset =
      after_paf_registry_open.reason == pc::StopReason::InstructionBoundary &&
      after_paf_registry_open.instructions == 7U &&
      after_paf_registry_open_library != nullptr &&
      after_paf_registry_open_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0xa089eca4U &&
      main.pc == 0x08a5b9a4U &&
      main.read_gpr(31U) == 0x089d7ae0U &&
      main.read_gpr(4U) == 0x09fee9e0U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x101U &&
      main.read_gpr(7U) == 0x09feee74U;
  check(reached_paf_registry_category_memset,
        "serviced PAF sceRegOpenRegistry probe did not reach pinned "
        "PAF registry category-name memset frontier");

  service_kernel_memset(*memory, main);
  const auto after_paf_registry_category_memset =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_registry_category_memset_library =
      linked_boundary.library();
  const auto reached_paf_registry_category_open =
      after_paf_registry_category_memset.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_registry_category_memset.instructions == 73U &&
      after_paf_registry_category_memset_library != nullptr &&
      after_paf_registry_category_memset_library->name == "sceReg" &&
      linked_boundary.function_index() == 1U &&
      linked_boundary.function_nid() == 0x1d8a762eU &&
      main.pc == 0x08a5bcbcU &&
      main.read_gpr(31U) == 0x089d7b04U &&
      main.read_gpr(4U) == kHarnessRegistryHandle &&
      main.read_gpr(5U) == 0x09fee9e0U && main.read_gpr(6U) == 2U &&
      main.read_gpr(7U) == 0x09feee24U;
  check(reached_paf_registry_category_open,
        "serviced PAF registry category-name memset probe did not reach "
        "pinned PAF sceRegOpenCategory frontier");

  service_registry_category_open(*memory, main);
  const auto after_paf_registry_category_open =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_registry_category_open_library =
      linked_boundary.library();
  const auto reached_paf_registry_key_name_memset =
      after_paf_registry_category_open.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_registry_category_open.instructions == 6U &&
      after_paf_registry_category_open_library != nullptr &&
      after_paf_registry_category_open_library->name == "Kernel_Library" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0xa089eca4U &&
      main.pc == 0x08a5b9a4U &&
      main.read_gpr(31U) == 0x089d7b1cU &&
      main.read_gpr(4U) == 0x09feeaf0U && main.read_gpr(5U) == 0U &&
      main.read_gpr(6U) == 0x101U &&
      main.read_gpr(7U) == 0x09feee24U;
  check(reached_paf_registry_key_name_memset,
        "serviced PAF sceRegOpenCategory probe did not reach pinned "
        "PAF registry key-name memset frontier");

  service_kernel_memset(*memory, main);
  const auto after_paf_registry_key_name_memset =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_registry_key_name_memset_library =
      linked_boundary.library();
  const auto reached_paf_registry_font_path_key_info =
      after_paf_registry_key_name_memset.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_registry_key_name_memset.instructions == 69U &&
      after_paf_registry_key_name_memset_library != nullptr &&
      after_paf_registry_key_name_memset_library->name == "sceReg" &&
      linked_boundary.function_index() == 4U &&
      linked_boundary.function_nid() == 0xd4475aa8U &&
      main.pc == 0x08a5bcd4U &&
      main.read_gpr(31U) == 0x089d7b44U &&
      main.read_gpr(4U) == kHarnessRegistryCategoryHandle &&
      main.read_gpr(5U) == 0x09feeaf0U &&
      main.read_gpr(6U) == 0x09feee28U &&
      main.read_gpr(7U) == 0x09feee2cU &&
      read_guest_u32(*memory, main, main.read_gpr(29U) + 16U) == 0U &&
      read_guest_string(*memory, main, main.read_gpr(5U)) == "path_name";
  check(reached_paf_registry_font_path_key_info,
        "serviced PAF registry key-name memset probe did not reach pinned "
        "PAF path_name sceRegGetKeyInfo frontier");

  service_registry_font_key_info(*memory, main);
  const auto after_paf_registry_font_path_key_info =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_registry_font_path_key_info_library =
      linked_boundary.library();
  const auto reached_paf_registry_close_category =
      after_paf_registry_font_path_key_info.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_registry_font_path_key_info.instructions == 7U &&
      after_paf_registry_font_path_key_info_library != nullptr &&
      after_paf_registry_font_path_key_info_library->name == "sceReg" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0x0cae832bU &&
      main.pc == 0x08a5bcb4U &&
      main.read_gpr(31U) == 0x089d7c88U &&
      main.read_gpr(4U) == kHarnessRegistryCategoryHandle &&
      main.read_gpr(5U) == 0x09feeaf0U &&
      main.read_gpr(6U) == 0x09feee28U &&
      main.read_gpr(7U) == 0x08a90000U;
  check(reached_paf_registry_close_category,
        "serviced PAF path_name sceRegGetKeyInfo probe did not reach pinned "
        "PAF sceRegCloseCategory frontier");

  service_registry_success(main);
  const auto after_paf_registry_close_category =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_registry_close_category_library =
      linked_boundary.library();
  const auto reached_paf_registry_close =
      after_paf_registry_close_category.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_registry_close_category.instructions == 2U &&
      after_paf_registry_close_category_library != nullptr &&
      after_paf_registry_close_category_library->name == "sceReg" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0xfa8a5739U &&
      main.pc == 0x08a5bcdcU &&
      main.read_gpr(31U) == 0x089d7c90U &&
      main.read_gpr(4U) == kHarnessRegistryHandle &&
      main.read_gpr(5U) == 0x09feeaf0U &&
      main.read_gpr(6U) == 0x09feee28U &&
      main.read_gpr(7U) == 0x08a90000U;
  check(reached_paf_registry_close,
        "serviced PAF sceRegCloseCategory probe did not reach pinned "
        "PAF sceRegCloseRegistry frontier");

  service_registry_success(main);
  const auto after_paf_registry_close =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const std::array<ExpectedBoundary, 7U> paf_second_registry_setup_prefix{{
      {"Kernel_Library", 2U, 0x092968f4U, 75U, 0x08a5b9b4U, 0x08a3c1c0U,
       0x4cU, 0U, 0x4cU, 0x08a8d0aaU},
      {"Kernel_Library", 5U, 0x5f10d406U, 73U, 0x08a5b9ccU, 0x08a3c20cU,
       1U, 0U, 0x4cU, 0U},
      {"Kernel_Library", 2U, 0x092968f4U, 99U, 0x08a5b9b4U, 0x08a3c1c0U,
       0x2acU, 0U, 0x2acU, 0x09350a00U},
      {"Kernel_Library", 5U, 0x5f10d406U, 73U, 0x08a5b9ccU, 0x08a3c20cU,
       1U, 0U, 0x2acU, 0U},
      {"Kernel_Library", 2U, 0x092968f4U, 50U, 0x08a5b9b4U, 0x08a3c1c0U,
       0x13d4U, 0U, 0x13d4U, 0U},
      {"Kernel_Library", 5U, 0x5f10d406U, 73U, 0x08a5b9ccU, 0x08a3c20cU,
       1U, 0U, 0x13d4U, 0U},
      {"Kernel_Library", 0U, 0xa089eca4U, 47U, 0x08a5b9a4U, 0x089d7fd8U,
       0x09feeaf0U, 0U, 0x110U, 0U},
  }};
  auto paf_second_registry_setup_summary = after_paf_registry_close;
  for (const auto& expected : paf_second_registry_setup_prefix) {
    expect_boundary(paf_second_registry_setup_summary, expected,
                    "PAF second registry setup prefix drifted before registry "
                    "open");
    service_expected_boundary(expected);
    paf_second_registry_setup_summary =
        scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                      pc::InstructionTiming{}, nullptr, &linked_boundary);
    capture_latched_bmp();
  }
  const auto* paf_second_registry_open_library = linked_boundary.library();
  const auto reached_paf_second_registry_open =
      paf_second_registry_setup_summary.reason ==
          pc::StopReason::InstructionBoundary &&
      paf_second_registry_setup_summary.instructions == 27U &&
      paf_second_registry_open_library != nullptr &&
      paf_second_registry_open_library->name == "sceReg" &&
      linked_boundary.function_index() == 3U &&
      linked_boundary.function_nid() == 0x92e41280U &&
      main.pc == 0x08a5bcccU &&
      main.read_gpr(31U) == 0x089d800cU &&
      main.read_gpr(4U) == 0x09feeaf0U && main.read_gpr(5U) == 2U &&
      main.read_gpr(6U) == 0x09feee20U && main.read_gpr(7U) == 0U;
  check(reached_paf_second_registry_open,
        "serviced PAF second registry setup prefix did not reach pinned "
        "second PAF sceRegOpenRegistry frontier");

  service_registry_open(*memory, main);
  const auto after_paf_second_registry_open =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const std::array<ExpectedBoundary, 3U> paf_second_registry_key_prefix{{
      {"Kernel_Library", 0U, 0xa089eca4U, 7U, 0x08a5b9a4U, 0x089d803cU,
       0x09feec00U, 0U, 0x101U, 0U},
      {"sceReg", 1U, 0x1d8a762eU, 73U, 0x08a5bcbcU, 0x089d8060U,
       kHarnessRegistryHandle, 0x09feec00U, 2U, 0x09feee24U},
      {"Kernel_Library", 0U, 0xa089eca4U, 6U, 0x08a5b9a4U, 0x089d8078U,
       0x09feed10U, 0U, 0x101U, 0x09feee24U},
  }};
  auto paf_second_registry_key_summary = after_paf_second_registry_open;
  for (const auto& expected : paf_second_registry_key_prefix) {
    expect_boundary(paf_second_registry_key_summary, expected,
                    "PAF second registry key prefix drifted before key info");
    if (std::string_view(expected.library) == "sceReg") {
      service_registry_category_open(*memory, main);
    } else {
      service_expected_boundary(expected);
    }
    paf_second_registry_key_summary =
        scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                      pc::InstructionTiming{}, nullptr, &linked_boundary);
    capture_latched_bmp();
  }
  const auto* paf_second_registry_key_info_library = linked_boundary.library();
  const auto reached_paf_registry_num_fonts_key_info =
      paf_second_registry_key_summary.reason ==
          pc::StopReason::InstructionBoundary &&
      paf_second_registry_key_summary.instructions == 69U &&
      paf_second_registry_key_info_library != nullptr &&
      paf_second_registry_key_info_library->name == "sceReg" &&
      linked_boundary.function_index() == 4U &&
      linked_boundary.function_nid() == 0xd4475aa8U &&
      main.pc == 0x08a5bcd4U &&
      main.read_gpr(31U) == 0x089d80a0U &&
      main.read_gpr(4U) == kHarnessRegistryCategoryHandle &&
      main.read_gpr(5U) == 0x09feed10U &&
      main.read_gpr(6U) == 0x09feee28U &&
      main.read_gpr(7U) == 0x09feee2cU &&
      read_guest_u32(*memory, main, main.read_gpr(29U) + 16U) == 0U &&
      read_guest_string(*memory, main, main.read_gpr(5U)) == "num_fonts";
  check(reached_paf_registry_num_fonts_key_info,
        "serviced second PAF registry key prefix did not reach pinned "
        "PAF num_fonts sceRegGetKeyInfo frontier");

  service_registry_font_key_info(*memory, main);
  const auto after_paf_registry_num_fonts_key_info =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_registry_num_fonts_key_info_library =
      linked_boundary.library();
  const auto reached_paf_second_registry_close_category =
      after_paf_registry_num_fonts_key_info.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_registry_num_fonts_key_info.instructions == 7U &&
      after_paf_registry_num_fonts_key_info_library != nullptr &&
      after_paf_registry_num_fonts_key_info_library->name == "sceReg" &&
      linked_boundary.function_index() == 0U &&
      linked_boundary.function_nid() == 0x0cae832bU &&
      main.pc == 0x08a5bcb4U &&
      main.read_gpr(31U) == 0x089d80d0U &&
      main.read_gpr(4U) == kHarnessRegistryCategoryHandle &&
      main.read_gpr(5U) == 0x09feed10U &&
      main.read_gpr(6U) == 0x09feee28U &&
      main.read_gpr(7U) == 0x13d4U;
  check(reached_paf_second_registry_close_category,
        "serviced PAF num_fonts sceRegGetKeyInfo probe did not reach pinned "
        "second PAF sceRegCloseCategory frontier");

  service_registry_success(main);
  const auto after_paf_second_registry_close_category =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const auto* after_paf_second_registry_close_category_library =
      linked_boundary.library();
  const auto reached_paf_second_registry_close =
      after_paf_second_registry_close_category.reason ==
          pc::StopReason::InstructionBoundary &&
      after_paf_second_registry_close_category.instructions == 2U &&
      after_paf_second_registry_close_category_library != nullptr &&
      after_paf_second_registry_close_category_library->name == "sceReg" &&
      linked_boundary.function_index() == 5U &&
      linked_boundary.function_nid() == 0xfa8a5739U &&
      main.pc == 0x08a5bcdcU &&
      main.read_gpr(31U) == 0x089d80d8U &&
      main.read_gpr(4U) == kHarnessRegistryHandle &&
      main.read_gpr(5U) == 0x09feed10U &&
      main.read_gpr(6U) == 0x09feee28U &&
      main.read_gpr(7U) == 0x13d4U;
  check(reached_paf_second_registry_close,
        "serviced second PAF sceRegCloseCategory probe did not reach pinned "
        "second PAF sceRegCloseRegistry frontier");

  service_registry_success(main);
  const auto after_paf_second_registry_close =
      scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                    pc::InstructionTiming{}, nullptr, &linked_boundary);
  capture_latched_bmp();
  const std::array<ExpectedBoundary, 4U> paf_pre_zero_pc_prefix{{
      {"Kernel_Library", 2U, 0x092968f4U, 1978U, 0x08a5b9b4U, 0x08a3c1c0U,
       4U, 0U, 4U, 0xfU},
      {"Kernel_Library", 5U, 0x5f10d406U, 733U, 0x08a5b9ccU, 0x08a3c20cU,
       1U, 0U, 4U, 0U},
      {"Kernel_Library", 2U, 0x092968f4U, 62U, 0x08a5b9b4U, 0x08a3c1c0U,
       0xcU, 0U, 0xcU, 0U},
      {"Kernel_Library", 5U, 0x5f10d406U, 733U, 0x08a5b9ccU, 0x08a3c20cU,
       1U, 0U, 0xcU, 0U},
  }};
  auto paf_zero_pc_summary = after_paf_second_registry_close;
  for (const auto& expected : paf_pre_zero_pc_prefix) {
    expect_boundary(paf_zero_pc_summary, expected,
                    "PAF pre-zero-PC setup prefix drifted");
    service_expected_boundary(expected);
    paf_zero_pc_summary =
        scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                      pc::InstructionTiming{}, nullptr, &linked_boundary);
    capture_latched_bmp();
  }
  const auto* post_bootstrap_library = linked_boundary.library();
  std::cerr << "post bootstrap reason="
            << static_cast<int>(paf_zero_pc_summary.reason)
            << " instructions=" << paf_zero_pc_summary.instructions << " lib="
            << (post_bootstrap_library == nullptr ? "<none>"
                                                  : post_bootstrap_library->name)
            << " index=" << linked_boundary.function_index() << " nid=0x"
            << std::hex << linked_boundary.function_nid() << " pc=0x"
            << main.pc << " ra=0x" << main.read_gpr(31U) << " a0=0x"
            << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
            << " a2=0x" << main.read_gpr(6U) << " a3=0x"
            << main.read_gpr(7U) << " manager=0x"
            << read_guest_u32(*memory, main, 0x08a8e21cU) << std::dec
            << '\n';
  auto linked_explore_summary = paf_zero_pc_summary;
  for (std::uint32_t step = 0U; step < 2000U; ++step) {
    const auto* linked_explore_library = linked_boundary.library();
    std::cerr << "linked explore step=" << step
              << " reason=" << static_cast<int>(linked_explore_summary.reason)
              << " instructions=" << linked_explore_summary.instructions
              << " lib="
              << (linked_explore_library == nullptr
                      ? "<none>"
                      : linked_explore_library->name)
              << " index=" << linked_boundary.function_index() << " nid=0x"
              << std::hex << linked_boundary.function_nid() << " pc=0x"
              << main.pc << " ra=0x" << main.read_gpr(31U) << " a0=0x"
              << main.read_gpr(4U) << " a1=0x" << main.read_gpr(5U)
              << " a2=0x" << main.read_gpr(6U) << " a3=0x"
              << main.read_gpr(7U) << " manager=0x"
              << read_guest_u32(*memory, main, 0x08a8e21cU);
    if (linked_explore_library != nullptr &&
        linked_explore_library->name == "IoFileMgrForUser" &&
        (linked_boundary.function_nid() == 0x109f50bcU ||
         linked_boundary.function_nid() == 0x54f5fb11U ||
         linked_boundary.function_nid() == 0xace946e8U)) {
      std::cerr << " path=\"" << read_guest_string(*memory, main, main.read_gpr(4U))
                << "\"";
    }
    std::cerr << std::dec << '\n';
    if (linked_explore_summary.reason !=
            pc::StopReason::InstructionBoundary ||
        linked_explore_library == nullptr) {
      break;
    }
    const auto name = linked_explore_library->name;
    const auto nid = linked_boundary.function_nid();
    if (name == "Kernel_Library" && nid == 0x092968f4U) {
      service_cpu_suspend_intr(main);
    } else if (name == "Kernel_Library" && nid == 0x5f10d406U) {
      service_registry_success(main);
    } else if (name == "Kernel_Library" && nid == 0xa089eca4U) {
      service_kernel_memset(*memory, main);
    } else if (name == "Kernel_Library" && nid == 0x1839852aU) {
      service_kernel_memcpy(*memory, main);
    } else if (name == "Kernel_Library" && nid == 0xbea46419U) {
      service_lwmutex_success(main);
    } else if (name == "Kernel_Library" && nid == 0x15b6446bU) {
      service_lwmutex_success(main);
    } else if (name == "ThreadManForUser" && nid == 0x19cff145U) {
      service_lwmutex_create(*memory, main);
    } else if (name == "ThreadManForUser" && nid == 0x55c20a00U) {
      service_event_flag_create(
          event_flags, main,
          main.pc < kPafLinkedLoadAddress ? kHarnessEventFlagUid
                                          : kHarnessPafEventFlagUid);
    } else if (name == "ThreadManForUser" && nid == 0x30fd48f0U) {
      service_event_flag_poll(event_flags, *memory, main);
    } else if (name == "ThreadManForUser" && nid == 0x402fcf22U) {
      service_event_flag_poll(event_flags, *memory, main);
      switch_to_next_ready_context(ready_contexts, main,
                                   main.read_gpr(2U) == 0U);
    } else if (name == "ThreadManForUser" && nid == 0x1fb15a32U) {
      service_event_flag_set(event_flags, main);
    } else if (name == "ThreadManForUser" && nid == 0x812346e4U) {
      service_event_flag_clear(event_flags, main);
    } else if (name == "ThreadManForUser" && nid == 0xd6da4ba1U) {
      service_sema_create(main);
    } else if (name == "ThreadManForUser" && nid == 0x4e3a1105U) {
      service_sema_wait(main);
    } else if (name == "ThreadManForUser" && nid == 0x3f53e640U) {
      service_sema_signal(main);
    } else if (name == "ThreadManForUser" && nid == 0x369ed59dU) {
      resume_from_import(main, kHarnessSystemTimeLow);
    } else if (name == "ThreadManForUser" && nid == 0x349d6d6cU) {
      resume_from_import(main, 0U);
    } else if (name == "ThreadManForUser" && nid == 0x446d8de6U) {
      harness_threads.push_back(service_thread_create(main, next_thread_uid++));
    } else if (name == "ThreadManForUser" && nid == 0xf475845dU) {
      const auto* thread = find_thread(harness_threads, main.read_gpr(4U));
      check(thread != nullptr, "sceKernelStartThread used unknown harness uid");
      const auto args = main.read_gpr(5U);
      const auto argp = main.read_gpr(6U);
      const auto gp = thread->entry < kPafLinkedLoadAddress
                          ? vshmain.module_info->global_pointer
                          : paf.module_info->global_pointer;
      auto parent_context = main;
      resume_from_import(parent_context, 0U);
      ready_contexts.push_back(parent_context);
      launch_created_thread(main, *thread, args, argp, gp);
    } else if (name == "ThreadManForUser" && nid == 0xceadeb47U) {
      resume_from_import(main, 0U);
      switch_to_next_ready_context(ready_contexts, main, true);
    } else if (name == "ThreadManForUser" && nid == 0xe81caf8fU) {
      service_callback_create(main, next_callback_uid++);
    } else if (name == "sceVshBridge" && nid == 0x21c243feU) {
      service_vshbridge_success(main);
    } else if (name == "sceVshBridge" && nid == 0x61001d64U) {
      service_vshbridge_ps_code(*memory, main);
    } else if (name == "sceVshBridge" && nid == 0x29cdffbaU) {
      service_vshbridge_u32_output_zero(*memory, main);
    } else if (name == "sceVshBridge" && nid == 0xc6395c03U) {
      service_ctrl_peek_buffer_positive(*memory, main);
    } else if (name == "sceVshBridge" && nid == 0xa5628f0dU) {
      const auto path = read_guest_string(*memory, main, main.read_gpr(4U));
      check(path.rfind("flash0:/", 0U) == 0U,
            "vshKernelLoadModuleVSH used an unexpected module path");
      resume_from_import(main, next_loaded_module_uid++);
    } else if (name == "sceVshBridge" &&
               (nid == 0x0296ca2bU || nid == 0x0543156cU ||
                nid == 0xdb7c3d5aU ||
                nid == 0xc949966cU)) {
      service_vshbridge_success(main);
    } else if (name == "sceVshCommonUtil" && nid == 0x2058ceaaU) {
      service_vsh_common_util_config_query(main);
    } else if (name == "sceVshCommonUtil" && nid == 0x34826464U) {
      service_vsh_common_util_int_config_read(*memory, main, 0U);
    } else if (name == "sceVshCommonUtil" && nid == 0x1d7e0b27U) {
      service_vsh_common_util_config_close(main);
    } else if (name == "sceVshCommonUtil" && nid == 0xa721b1d1U) {
      service_vsh_common_util_u32_output_zero(*memory, main);
    } else if (name == "sceVshCommonUtil" && nid == 0x38c93c16U) {
      resume_from_import(main, 0U);
    } else if (name == "sceCtrl" && nid == 0x3a622550U) {
      service_ctrl_peek_buffer_positive(*memory, main);
    } else if (name == "scePower" && nid == 0x04b7766eU) {
      service_power_register_callback(main);
    } else if (name == "scePower" &&
               (nid == 0x469989adU || nid == 0x737486f2U ||
                nid == 0x843fbf43U || nid == 0xb8d7b3fbU ||
                nid == 0xefd3c963U)) {
      resume_from_import(main, 0U);
    } else if (name == "scePower" &&
               (nid == 0x87440f5eU || nid == 0x0afd0d8bU)) {
      resume_from_import(main, 1U);
    } else if (name == "scePower" &&
               (nid == 0x1e490401U || nid == 0xd3075926U)) {
      resume_from_import(main, 0U);
    } else if (name == "scePower" && nid == 0x2085d15dU) {
      resume_from_import(main, 100U);
    } else if (name == "sceRtc" && nid == 0xfb3b18cdU) {
      service_rtc_register_callback(main);
    } else if (name == "sceRtc" &&
               (nid == 0x3f7ad767U || nid == 0xc2ddbeb5U ||
                nid == 0x7ed29e40U || nid == 0x44f45e05U ||
                nid == 0x26d25a5dU || nid == 0xf2a4afe5U ||
                nid == 0xe6605bcaU || nid == 0x26d7a24aU ||
                nid == 0xe51b4b7aU || nid == 0xcf3a2ca8U ||
                nid == 0xdbf74f1bU || nid == 0x42842c77U)) {
      service_rtc_current_tick(*memory, main);
    } else if (name == "sceRtc" &&
               (nid == 0xe7c27d1bU || nid == 0x4cfa57b0U)) {
      service_rtc_current_clock(*memory, main);
    } else if (name == "sceRtc" && nid == 0x6ff40accU) {
      service_rtc_current_clock(*memory, main);
    } else if (name == "sceRtc" && nid == 0x57726bc1U) {
      resume_from_import(main, 0U);
    } else if (name == "UtilsForUser" &&
               (nid == 0x3ee30821U || nid == 0x79d1c3faU)) {
      service_cache_success(main);
    } else if (name == "InterruptManager" &&
               (nid == 0xca04a2b9U || nid == 0xfb8e22ecU)) {
      service_interrupt_success(main);
    } else if (name == "sceGe_user" && nid == 0xe47e40e4U) {
      service_ge_edram_get_addr(main);
    } else if (name == "sceGe_user" && nid == 0xab49e76aU) {
      service_ge_list_enqueue(main);
    } else if (name == "sceGe_user" && nid == 0xe0d68148U) {
      resume_from_import(main, 0U);
    } else if (name == "sceGe_user" && nid == 0x03444eb4U) {
      service_ge_list_sync(main);
    } else if (name == "sceGe_user" && nid == 0xb287bd61U) {
      service_ge_draw_sync(main);
    } else if (name == "sceDisplay" &&
               pruntime::display_import_supported({name, nid})) {
      const auto result = pruntime::service_display_import({name, nid}, main,
                                                           *memory, display);
      check(result.status == pruntime::DisplayImportServiceStatus::Handled,
            "VSH/PAF display import service rejected a supported import");
      resume_from_import(main, main.read_gpr(2U));
    } else if (name == "sceReg" && nid == 0x92e41280U) {
      service_registry_open(*memory, main);
    } else if (name == "sceReg" && nid == 0x1d8a762eU) {
      service_registry_category_open(*memory, main);
    } else if (name == "sceReg" && nid == 0xd4475aa8U) {
      service_registry_font_key_info(*memory, main);
    } else if (name == "sceReg" &&
               (nid == 0x0cae832bU || nid == 0xfa8a5739U)) {
      service_registry_success(main);
    } else if (name == "IoFileMgrForUser" && nid == 0x109f50bcU) {
      service_flash0_open();
    } else if (name == "IoFileMgrForUser" && nid == 0x6a638d83U) {
      service_flash0_read();
    } else if (name == "IoFileMgrForUser" && nid == 0x27eb27b8U) {
      service_flash0_lseek();
    } else if (name == "IoFileMgrForUser" && nid == 0x810c4bc3U) {
      service_flash0_close();
    } else if (name == "IoFileMgrForUser" && nid == 0x54f5fb11U) {
      const auto path = read_guest_string(*memory, main, main.read_gpr(4U));
      check(path == "kemulator:" || path == "fatms0:",
            "VSH/PAF sceIoDevctl used an unexpected device path");
      if (path == "fatms0:" && main.read_gpr(5U) == 0x02415821U) {
        resume_from_import(main, 0U);
      } else {
        service_io_missing(main);
      }
    } else if (name == "IoFileMgrForUser" && nid == 0xace946e8U) {
      service_io_missing(main);
    } else if (name == "sceAudio" && nid == 0x5ec81c55U) {
      service_audio_ch_reserve(main, next_audio_channel);
    } else if (name == "sceAudio" &&
               (nid == 0xcb2e439eU || nid == 0x95fd0c2dU ||
                nid == 0xb7e1d8e7U || nid == 0x6fc46853U ||
                nid == 0x8c1009b2U || nid == 0x136caf51U ||
                nid == 0xe2d56b2dU || nid == 0x13f592bcU)) {
      resume_from_import(main, 0U);
    } else if (name == "sceVaudio" &&
               (nid == 0x03b6807dU || nid == 0x67585dfdU ||
                nid == 0x8986295eU || nid == 0x346fbe94U ||
                nid == 0xcbd4ac51U)) {
      resume_from_import(main, 0U);
    } else if (name == "sceUmdUser" && nid == 0xaee7404dU) {
      resume_from_import(main, 0U);
    } else if (name == "sceUmdUser" && nid == 0xc6183d47U) {
      check(read_guest_string(*memory, main, main.read_gpr(5U)) == "disc0:",
            "VSH sceUmdActivate used an unexpected drive alias");
      resume_from_import(main, 0U);
    } else if (name == "sceUmdUser" &&
               (nid == 0x8ef08fceU || nid == 0x56202973U ||
                nid == 0x4a9e5e29U)) {
      resume_from_import(main, 0U);
    } else if (name == "sceUmdUser" && nid == 0x6b4a146cU) {
      resume_from_import(main, kHarnessUmdPresentReady);
    } else if (name == "sceUmdUser" && nid == 0x46ebb729U) {
      resume_from_import(main, 1U);
    } else if (name == "sceUsb" &&
               (nid == 0xae5de6afU || nid == 0x586db82cU ||
                nid == 0xc2464fa0U || nid == 0xc572a9c8U ||
                nid == 0x8bfc3de8U)) {
      resume_from_import(main, 0U);
    } else if (name == "sceUsb" && nid == 0xc21645a4U) {
      resume_from_import(main, kHarnessUsbActivated);
    } else {
      break;
    }
    linked_explore_summary =
        scheduler.run(main, media_engine, *memory, interpreter, 10000U,
                      pc::InstructionTiming{}, nullptr, &linked_boundary);
    capture_latched_bmp();
  }
  check(bmp_output_path.empty() || wrote_bmp,
        "requested VSH BMP output but the visual probe reached no latched "
        "frame");
#else
  static_cast<void>(bmp_output_path);
  std::cout << "linked VSH/PAF probe skipped; PSP_VSHMAIN_PRX or "
               "PSP_PAF_PRX is not set\n";
#endif
}

void verify_paf_provider_inventory() {
#if defined(PSP_PAF_PRX)
  const auto bytes = read_all(PSP_PAF_PRX);
  check(bytes.size() == kPafRawSize, "paf.prx raw size drifted");
  check(psprecomp::crypto::sha256(bytes).lower_hex() == kPafSha256,
        "paf.prx raw SHA-256 drifted");

  const auto loaded =
      pb::PrxImage::parse(bytes, pb::RelocationDialect::loadcore)
          .load(kVshmainLoadAddress);
  bool exports_first_vshmain_paf_nid = false;
  check(loaded.entry == 0x08837f04U, "paf.prx entry drifted");
  check(loaded.segments.size() == 2U, "paf.prx segment count drifted");
  check(loaded.imports.size() == 18U,
        "paf.prx import-library count drifted");
  check(loaded.exports.size() == 2U,
        "paf.prx export-library count drifted");
  check(loaded.module_info.has_value() &&
            loaded.module_info->name == "scePaf_Module",
        "paf.prx module info drifted");
  for (const auto& library : loaded.exports) {
    exports_first_vshmain_paf_nid =
        exports_first_vshmain_paf_nid ||
        std::find(library.function_nids.begin(), library.function_nids.end(),
                  kFirstVshmainPafNid) != library.function_nids.end();
  }
  check(!loaded.exports[0].name.has_value() &&
            loaded.exports[0].function_nids.size() == 2U &&
            loaded.exports[0].variable_nids.size() == 3U,
        "paf.prx anonymous export inventory drifted");
  check(loaded.exports[1].name.has_value() &&
            *loaded.exports[1].name == "scePaf" &&
            loaded.exports[1].function_nids.size() == 1078U &&
            loaded.exports[1].variable_nids.size() == 24U,
        "paf.prx scePaf export inventory drifted");
  check(exports_first_vshmain_paf_nid,
        "paf.prx no longer exports the first vshmain scePaf NID");
#else
  std::cout << "PAF provider inventory skipped; PSP_PAF_PRX is not set\n";
#endif
}

void verify_flash0_resource_routing() {
#if defined(PSP_FIRMWARE_FLASH0)
  pruntime::Flash0HostPathRouter router(PSP_FIRMWARE_FLASH0);

  const auto topmenu =
      router.read_file("flash0:/vsh/resource/topmenu_plugin.rco");
  check(topmenu.status == pruntime::Flash0HostPathStatus::Ok,
        "flash0 topmenu_plugin.rco did not resolve/read");
  check(topmenu.bytes.size() == kTopmenuPluginRcoRawSize,
        "flash0 topmenu_plugin.rco size drifted");
  check(psprecomp::crypto::sha256(topmenu.bytes).lower_hex() ==
            kTopmenuPluginRcoSha256,
        "flash0 topmenu_plugin.rco SHA-256 drifted");

  const auto latin_font = router.read_file("flash0:/font/ltn0.pgf");
  check(latin_font.status == pruntime::Flash0HostPathStatus::Ok,
        "flash0 ltn0.pgf did not resolve/read");
  check(latin_font.bytes.size() == kLatinFontRawSize,
        "flash0 ltn0.pgf size drifted");
  check(psprecomp::crypto::sha256(latin_font.bytes).lower_hex() ==
            kLatinFontSha256,
        "flash0 ltn0.pgf SHA-256 drifted");

  check(router.read_file("flash1:/vsh/resource/topmenu_plugin.rco").status ==
            pruntime::Flash0HostPathStatus::UnsupportedDevice,
        "flash0 router accepted a non-flash0 device");
  check(router.read_file("flash0:/kd/init.prx").status ==
            pruntime::Flash0HostPathStatus::UnsupportedFlash0Path,
        "flash0 router accepted an unsupported Flash0 folder");
  check(router.read_file("flash0:/vsh/resource/../module/vshmain.prx").status ==
            pruntime::Flash0HostPathStatus::PathTraversal,
        "flash0 router accepted traversal");
  check(router.read_file("flash0:/vsh/resource/__missing__.rco").status ==
            pruntime::Flash0HostPathStatus::MissingHostFile,
        "flash0 router did not report missing supported resource file");
#else
  std::cout << "Flash0 VSH resource routing skipped; "
               "PSP_FIRMWARE_FLASH0 is not set\n";
#endif
}

}  // namespace

int main(const int argc, const char* const argv[]) {
  try {
    check(argc == 1 ||
              (argc == 3 && std::string_view(argv[1]) == "--bmp-output"),
          "usage: psprecomp-vshmain-inventory-test [--bmp-output path.bmp]");
    const std::string bmp_output_path = argc == 3 ? argv[2] : "";
    verify_vshmain_inventory();
    probe_vshmain_first_boundary();
    probe_noninteractive_xmb_visual_frontier();
    probe_paf_provider_module_start_frontier();
    probe_vshmain_with_linked_paf_provider_frontier(bmp_output_path);
    verify_paf_provider_inventory();
    verify_flash0_resource_routing();
    std::cout << "VSH main inventory tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "VSH main inventory test failed: " << error.what() << '\n';
    return 1;
  }
}
