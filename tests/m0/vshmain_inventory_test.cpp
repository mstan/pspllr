#include "prx_loader.hpp"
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
constexpr std::uint32_t kHarnessRegistryHandle = 0xb01U;
constexpr std::uint32_t kHarnessRegistryCategoryHandle = 0xb02U;
constexpr std::uint32_t kHarnessRegistryTypeInt = 2U;
constexpr std::uint32_t kHarnessRegistryCategoryVersion = 102U;
constexpr std::uint32_t kHarnessFplBlockBase = 0x08b00000U;
constexpr std::uint32_t kHarnessSecondFplBlockBase = 0x09500000U;
constexpr std::uint32_t kHarnessSystemTimeLow = 0x00010000U;
constexpr std::uint32_t kHarnessTotalMemoryBytes = 32U * 1024U * 1024U;
constexpr std::uint32_t kHarnessIoNotFound = 0x80010002U;

struct HarnessThread final {
  std::uint32_t uid{};
  std::uint32_t entry{};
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

HarnessThread service_thread_create(pc::CpuState& state) {
  HarnessThread thread{kHarnessVshThreadUid, state.read_gpr(5U)};
  resume_from_import(state, kHarnessVshThreadUid);
  return thread;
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

void service_ge_list_enqueue(pc::CpuState& state) {
  resume_from_import(state, kHarnessGeListId);
}

void service_ge_list_sync(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_ge_draw_sync(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_vsh_common_util_config_query(pc::CpuState& state) {
  resume_from_import(state, 0U);
}

void service_vshbridge_success(pc::CpuState& state) {
  resume_from_import(state, 0U);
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

void service_event_flag_create(pc::CpuState& state,
                               const std::uint32_t uid =
                                   kHarnessEventFlagUid) {
  resume_from_import(state, uid);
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
  const auto capture_latched_bmp = [&] {
    if (bmp_output_path.empty() || wrote_bmp) return;
    const auto debug_frame = pruntime::present_latched_bmp(display, *memory);
    if (debug_frame.status != psprecomp::display::DisplayControllerStatus::Ok) {
      return;
    }
    write_vsh_bmp_artifact(bmp_output_path, debug_frame);
    wrote_bmp = true;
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

  const auto vsh_thread = service_thread_create(main);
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

  service_event_flag_create(main);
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

  service_event_flag_create(main, kHarnessPafEventFlagUid);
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
