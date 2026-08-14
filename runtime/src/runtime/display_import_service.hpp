#pragma once

#include "cpu_state.hpp"
#include "display_surface.hpp"
#include "machine_memory.hpp"

#include <cstdint>
#include <string>

namespace psprecomp::runtime {

constexpr std::uint32_t kSceDisplayGetFrameBufNid = 0xeeda2e54U;
constexpr std::uint32_t kSceDisplaySetFrameBufNid = 0x289d82feU;
constexpr std::uint32_t kSceDisplayGetModeNid = 0xdea197d4U;
constexpr std::uint32_t kSceDisplaySetModeNid = 0x0e20f177U;
constexpr std::uint32_t kSceDisplayGetVcountNid = 0x9c6eaad7U;
constexpr std::uint32_t kSceDisplayWaitVblankStartNid = 0x984c27e7U;
constexpr std::uint32_t kSceDisplayOk = 0U;
constexpr std::uint32_t kSceDisplayErrorInvalidAddress = 0x80000103U;
constexpr std::uint32_t kSceDisplayErrorInvalidSize = 0x80000104U;
constexpr std::uint32_t kSceDisplayErrorInvalidSync = 0x80000107U;
constexpr std::uint32_t kSceDisplayErrorInvalidFormat = 0x80000108U;
constexpr std::uint32_t kSceDisplayErrorUnsupportedImport = 0x80020001U;

struct DisplayImportCall final {
  std::string library;
  std::uint32_t nid{};
};

enum class DisplayImportServiceStatus : std::uint8_t {
  Handled,
  UnsupportedImport,
  InvalidSync,
  InvalidOutputPointer,
  InvalidDisplayMode,
  NoFramebufferState,
  InvalidFramebufferRequest,
};

struct DisplayImportServiceResult final {
  DisplayImportServiceStatus status{DisplayImportServiceStatus::UnsupportedImport};
  std::uint32_t return_value{kSceDisplayErrorUnsupportedImport};
};

[[nodiscard]] bool display_import_supported(
    const DisplayImportCall& call) noexcept;
[[nodiscard]] DisplayImportServiceResult service_display_import(
    const DisplayImportCall& call, cpu::CpuState& state,
    memory::MachineMemory& memory, RuntimeDisplaySurface& display) noexcept;

}  // namespace psprecomp::runtime
