#pragma once

#include "cpu_state.hpp"
#include "display_surface.hpp"
#include "profile.hpp"
#include "prx_loader.hpp"
#include "scheduler.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace psprecomp::loadcore {
class MemoryAdapter;
}

namespace psprecomp::memory {
class MachineMemory;
}

namespace psprecomp::runtime {

// This is a deliberately finite, data-only entry contract for one real PRX.
// It is a DEV_ORACLE input boundary, not a general firmware manifest format.
struct PrxEntryManifest final {
  std::string schema;
  std::string manifest_id;
  std::string artifact_id;
  std::uint64_t artifact_size{};
  std::string artifact_sha256;
  baremetal::RelocationDialect relocation_dialect{
      baremetal::RelocationDialect::unspecified};
  std::uint32_t load_address{};
  std::uint32_t elf_entry_offset{};
  std::string relocated_image_digest;
  std::string machine_profile_digest;
  cpu::ExecutionProvenance provenance;
  std::uint32_t initial_a0{};
  std::uint32_t initial_a1{};
  std::uint32_t initial_sp{};
  std::uint32_t initial_ra{};
  std::size_t boundary_instruction_count{};
  std::string boundary_library;
  std::size_t boundary_function_index{};
  std::uint32_t boundary_nid{};
  std::uint32_t boundary_stub_pc{};
};

enum class ManifestValidationStatus : std::uint8_t {
  Valid,
  SchemaRejected,
  RawIdentityRejected,
  RelocatedIdentityRejected,
  ProfileRejected,
  EntryRejected,
  ProvenanceRejected,
  BoundaryRejected,
};

struct ManifestValidationResult final {
  ManifestValidationStatus status{ManifestValidationStatus::SchemaRejected};
  std::string detail;

  [[nodiscard]] bool valid() const noexcept {
    return status == ManifestValidationStatus::Valid;
  }
};

// Returns a value so tests can prove that changing any authoritative field is
// rejected without exposing mutable registered authority to callers.
[[nodiscard]] PrxEntryManifest registered_icache_entry_manifest();
[[nodiscard]] ManifestValidationResult validate_prx_entry_manifest(
    const PrxEntryManifest& manifest);

enum class LoaderLoadStatus : std::uint8_t {
  Ready,
  AlreadyLoaded,
  ManifestRejected,
  ArtifactRejected,
  PrxRejected,
  RelocatedIdentityRejected,
  EntryRejected,
  InstallationRejected,
  HostFailure,
};

struct LoaderLoadResult final {
  LoaderLoadStatus status{LoaderLoadStatus::ManifestRejected};
  std::string detail;

  [[nodiscard]] bool ready() const noexcept {
    return status == LoaderLoadStatus::Ready;
  }
};

enum class LoaderRunStatus : std::uint8_t {
  ImportBoundary,
  WatchdogExpired,
  NoInput,
  BoundaryPending,
  CpuFault,
  NoRunnableCpu,
  SchedulerRejected,
  BoundaryRejected,
  HostFailure,
};

struct ImportStop final {
  std::string library;
  std::uint16_t version{};
  std::size_t function_index{};
  std::uint32_t nid{};
  std::uint32_t stub_pc{};
};

enum class LoaderImportServiceStatus : std::uint8_t {
  Serviced,
  NoPendingImport,
  ImportMismatch,
};

struct LoaderImportServiceRequest final {
  std::string library;
  std::uint32_t nid{};
  std::uint32_t stub_pc{};
  std::uint32_t return_value{};
};

struct LoaderImportServiceResult final {
  LoaderImportServiceStatus status{LoaderImportServiceStatus::NoPendingImport};
  cpu::CpuState main{cpu::CoreId::Main};
  std::optional<ImportStop> import;
  std::string detail;
};

// A copied, non-authoritative view for diagnostics/tests. In particular, this
// never exposes LoadedPrx::memory: that shared pointer is write-capable guest
// memory authority and must remain owned by the session after seal.
struct LoadedPrxInspection final {
  std::size_t segment_count{};
  std::uint32_t first_segment_runtime_address{};
  std::uint32_t first_segment_size{};
  bool offline_bytes_relinquished{};
  bool attachment_sealed{};
  bool attachment_callback_faulted{};
};

struct LoaderRunReport final {
  LoaderRunStatus status{LoaderRunStatus::NoInput};
  std::size_t retired_instructions{};
  std::uint64_t cycle{};
  cpu::CpuState main{cpu::CoreId::Main};
  std::string memory_digest;
  std::optional<ImportStop> import;
  std::string detail;
};

// Owns the host-loader product, its only authoritative MachineMemory owner,
// both CPU contexts, scheduler, and interpreter. It stops before an
// inventoried import and never supplies a host implementation for that import.
// This is not guest LoadCore execution, firmware boot, or a display runtime.
class LoaderInterpreterSession final {
 public:
  LoaderInterpreterSession();

  LoaderInterpreterSession(const LoaderInterpreterSession&) = delete;
  LoaderInterpreterSession& operator=(const LoaderInterpreterSession&) = delete;

  [[nodiscard]] LoaderLoadResult load_icache_entry(
      const std::string& artifact_path);
  [[nodiscard]] LoaderRunReport run_until_external_boundary(
      std::size_t instruction_watchdog,
      cpu::SchedulerHooks* hooks = nullptr);
  [[nodiscard]] LoaderImportServiceResult service_pending_import(
      const LoaderImportServiceRequest& request);
  [[nodiscard]] LoaderImportServiceResult service_pending_display_import();
  void schedule(std::uint64_t deadline, cpu::CoreId target, std::uint32_t kind,
                std::uint64_t payload = 0U);

  [[nodiscard]] const cpu::CpuState& main_state() const noexcept;
  [[nodiscard]] const cpu::CpuState& media_engine_state() const noexcept;
  [[nodiscard]] std::optional<LoadedPrxInspection> inspect_loaded_image()
      const noexcept;

 private:
  [[nodiscard]] LoaderRunReport report(LoaderRunStatus status,
                                        std::string detail) const;

  machine::MachineProfile profile_;
  std::shared_ptr<memory::MachineMemory> memory_;
  std::shared_ptr<loadcore::MemoryAdapter> adapter_;
  std::unique_ptr<baremetal::LoadedPrx> loaded_;
  cpu::CpuState main_;
  cpu::CpuState media_engine_;
  cpu::CooperativeScheduler scheduler_;
  cpu::Interpreter interpreter_;
  cpu::InstructionTiming timing_;
  RuntimeDisplaySurface display_;
  std::size_t retired_instructions_{};
  bool boundary_pending_{};
  std::optional<ImportStop> import_;
};

}  // namespace psprecomp::runtime
