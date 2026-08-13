#pragma once

#include "machine_memory.hpp"
#include "scheduler.hpp"

#include <cstdint>
#include <string>

namespace psprecomp::loadcore {

// Fixed data-only contract for the source-owned no-import lifecycle fixture.
// This is an admission input, not a guest LoadCore manifest or module ABI.
struct LifecyclePrxManifest final {
  std::string schema;
  std::string manifest_id;
  std::string artifact_id;
  std::uint64_t artifact_size{};
  std::string artifact_sha256;
  std::uint32_t load_address{};
  std::uint32_t entry_offset{};
  std::string relocated_image_digest;
  std::string machine_profile_digest;
};

[[nodiscard]] LifecyclePrxManifest registered_lifecycle_prx_manifest();
[[nodiscard]] bool validate_lifecycle_prx_manifest(
    const LifecyclePrxManifest& manifest) noexcept;

// A separate fixed no-import CPU framebuffer writer. This admits bytes only;
// it does not configure or observe a PSP display device.
struct FramebufferPrxManifest final {
  std::string schema;
  std::string manifest_id;
  std::string artifact_id;
  std::uint64_t artifact_size{};
  std::string artifact_sha256;
  std::uint32_t load_address{};
  std::uint32_t entry_offset{};
  std::uint32_t boundary_offset{};
  std::string relocated_image_digest;
  std::string machine_profile_digest;
};

[[nodiscard]] FramebufferPrxManifest registered_framebuffer_blit_prx_manifest();
[[nodiscard]] bool validate_framebuffer_blit_prx_manifest(
    const FramebufferPrxManifest& manifest) noexcept;

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
// Test-only mutations of an already raw-authenticated loader image. This is
// compiled only into the explicit generated-fixture test lane.
enum class LifecyclePrxTestMutation : std::uint8_t {
  RelocatedIdentity,
  SegmentRange,
};
#endif

enum class DynamicPrxAdmissionStatus : std::uint8_t {
  Admitted,
  ArtifactRejected,
  PrxRejected,
  IdentityRejected,
  ImportRejected,
  EntryRejected,
  MemoryRejected,
  HostFailure,
};

struct DynamicPrxAdmissionResult final {
  DynamicPrxAdmissionStatus status{DynamicPrxAdmissionStatus::ArtifactRejected};
  std::string detail;
  memory::PostSealModuleResult memory_result;

  [[nodiscard]] bool admitted() const noexcept {
    return status == DynamicPrxAdmissionStatus::Admitted;
  }
};

// Parses and fully authenticates the fixed no-import fixture before asking
// MachineMemory to consume the scheduler receipt and mutate its sealed state.
// It deliberately does not attach a LoadedPrx, resolve imports, register an
// export, create a thread, or execute the module.
[[nodiscard]] DynamicPrxAdmissionResult admit_lifecycle_prx(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    cpu::SchedulerQuiescenceReceipt& receipt, const std::string& artifact_path);
[[nodiscard]] DynamicPrxAdmissionResult admit_framebuffer_blit_prx(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    cpu::SchedulerQuiescenceReceipt& receipt, const std::string& artifact_path);

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
[[nodiscard]] DynamicPrxAdmissionResult admit_lifecycle_prx_for_test(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    cpu::SchedulerQuiescenceReceipt& receipt, const std::string& artifact_path,
    LifecyclePrxTestMutation mutation);
#endif

}  // namespace psprecomp::loadcore
