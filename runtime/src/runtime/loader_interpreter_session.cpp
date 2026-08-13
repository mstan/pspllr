#include "loader_interpreter_session.hpp"

#include "display_import_service.hpp"
#include "import_boundary.hpp"
#include "machine_memory.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"
#include "prx_image_identity.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>
#include <vector>

namespace psprecomp::runtime {
namespace {

constexpr char kSchema[] = "psprecomp.prx-entry.v1";
constexpr char kManifestId[] = "psprecomp/icache-elf-entry-v1";
constexpr char kArtifactId[] = "pspautotests/cpu/icache/icache.prx";
constexpr char kRawSha256[] =
    "f150010b2994f22f764fac703dc8ad7271bdff798344ba4c177a532bd4598f11";
constexpr char kRelocatedImageDigest[] =
    "sha256:relocated-image-v1:"
    "a256a41fb8b4b32106fe0a1b6f50f4e19dad0b9b90c064fc9693babcf66644f2";
constexpr char kProfileDigest[] =
    "6455c6dac80a433559beb42b43ca85fddbcf243f12acbb9213980e62d6bd787d";
constexpr std::uint32_t kLoadAddress = 0x08804000U;
constexpr std::uint32_t kEntryOffset = 0x000000acU;
constexpr std::uint32_t kInitialStack = 0x09fff000U;
constexpr std::uint32_t kInitialReturn = 0x0badf00dU;
constexpr std::uint32_t kCreateThreadStub = 0x08816cbcU;
constexpr std::uint32_t kCreateThreadNid = 0x446d8de6U;
constexpr std::size_t kCreateThreadIndex = 9U;
constexpr std::size_t kCreateThreadInstructions = 31U;
constexpr std::uint64_t kArtifactSize = 111546U;

const PrxEntryManifest& canonical_manifest() {
  static const PrxEntryManifest manifest{
      kSchema,
      kManifestId,
      kArtifactId,
      kArtifactSize,
      kRawSha256,
      baremetal::RelocationDialect::unspecified,
      kLoadAddress,
      kEntryOffset,
      kRelocatedImageDigest,
      kProfileDigest,
      {kArtifactId,
       ".text",
       "ELF entry e_entry=0x000000ac",
       kRelocatedImageDigest,
       "PrxImage+MemoryAdapter",
       1U},
      0x11112222U,
      0x33334444U,
      kInitialStack,
      kInitialReturn,
      kCreateThreadInstructions,
      "ThreadManForUser",
      kCreateThreadIndex,
      kCreateThreadNid,
      kCreateThreadStub,
  };
  return manifest;
}

ManifestValidationResult reject(const ManifestValidationStatus status,
                                std::string detail) {
  return {status, std::move(detail)};
}

bool same_provenance(const cpu::ExecutionProvenance& left,
                     const cpu::ExecutionProvenance& right) noexcept {
  return left.module == right.module && left.segment == right.segment &&
         left.edge == right.edge &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch == right.instruction_visibility_epoch;
}

std::optional<std::vector<std::uint8_t>> read_exact_file(
    const std::string& path, const std::uint64_t expected_size,
    std::string& detail) {
  std::error_code size_error;
  const auto size = std::filesystem::file_size(path, size_error);
  if (size_error || size != expected_size ||
      size > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
    detail = "PRX artifact size does not match the registered manifest";
    return std::nullopt;
  }
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    detail = "PRX artifact could not be opened";
    return std::nullopt;
  }
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  stream.read(reinterpret_cast<char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
  if (!stream || stream.peek() != std::ifstream::traits_type::eof()) {
    detail = "PRX artifact could not be read exactly";
    return std::nullopt;
  }
  return bytes;
}

bool same_import(const ImportStop& actual, const PrxEntryManifest& manifest) {
  return actual.library == manifest.boundary_library &&
         actual.function_index == manifest.boundary_function_index &&
         actual.nid == manifest.boundary_nid &&
         actual.stub_pc == manifest.boundary_stub_pc;
}

class RejectingSchedulerHooks final : public cpu::SchedulerHooks {
 public:
  [[nodiscard]] bool before_barrier(cpu::BarrierReason, cpu::CoreId,
                                    cpu::CoreId, std::uint64_t) noexcept override {
    return false;
  }

  void deliver_event(const cpu::ScheduledEvent& event, cpu::CpuState& main,
                     cpu::CpuState& media_engine) noexcept override {
    static_cast<void>(event);
    static_cast<void>(main);
    static_cast<void>(media_engine);
  }
};

bool executable_entry(const baremetal::LoadedPrx& loaded,
                      const std::uint32_t entry) noexcept {
  for (const auto& segment : loaded.segments) {
    if ((segment.flags & baremetal::kElfProgramFlagExecutable) == 0U ||
        entry < segment.runtime_address) {
      continue;
    }
    const auto offset = static_cast<std::uint64_t>(entry) -
                        static_cast<std::uint64_t>(segment.runtime_address);
    if (offset <= segment.file_size && 4U <= segment.file_size - offset) {
      return true;
    }
  }
  return false;
}

}  // namespace

PrxEntryManifest registered_icache_entry_manifest() {
  return canonical_manifest();
}

ManifestValidationResult validate_prx_entry_manifest(
    const PrxEntryManifest& manifest) {
  const auto& expected = canonical_manifest();
  if (manifest.schema != expected.schema || manifest.manifest_id != expected.manifest_id ||
      manifest.relocation_dialect != expected.relocation_dialect) {
    return reject(ManifestValidationStatus::SchemaRejected,
                  "PRX entry manifest schema or relocation dialect changed");
  }
  if (manifest.artifact_id != expected.artifact_id ||
      manifest.artifact_size != expected.artifact_size ||
      manifest.artifact_sha256 != expected.artifact_sha256) {
    return reject(ManifestValidationStatus::RawIdentityRejected,
                  "PRX entry manifest raw artifact identity changed");
  }
  if (manifest.relocated_image_digest != expected.relocated_image_digest) {
    return reject(ManifestValidationStatus::RelocatedIdentityRejected,
                  "PRX entry manifest relocated-image identity changed");
  }
  if (manifest.machine_profile_digest != expected.machine_profile_digest) {
    return reject(ManifestValidationStatus::ProfileRejected,
                  "PRX entry manifest machine profile changed");
  }
  if (manifest.load_address != expected.load_address ||
      manifest.elf_entry_offset != expected.elf_entry_offset ||
      manifest.initial_a0 != expected.initial_a0 ||
      manifest.initial_a1 != expected.initial_a1 ||
      manifest.initial_sp != expected.initial_sp ||
      manifest.initial_ra != expected.initial_ra) {
    return reject(ManifestValidationStatus::EntryRejected,
                  "PRX entry manifest entry state changed");
  }
  if (!same_provenance(manifest.provenance, expected.provenance)) {
    return reject(ManifestValidationStatus::ProvenanceRejected,
                  "PRX entry manifest execution provenance changed");
  }
  if (manifest.boundary_instruction_count != expected.boundary_instruction_count ||
      manifest.boundary_library != expected.boundary_library ||
      manifest.boundary_function_index != expected.boundary_function_index ||
      manifest.boundary_nid != expected.boundary_nid ||
      manifest.boundary_stub_pc != expected.boundary_stub_pc) {
    return reject(ManifestValidationStatus::BoundaryRejected,
                  "PRX entry manifest external boundary changed");
  }
  return {ManifestValidationStatus::Valid, {}};
}

LoaderInterpreterSession::LoaderInterpreterSession()
    : profile_(machine::MachineProfile::locked_01g_661(0U)),
      main_(cpu::CoreId::Main), media_engine_(cpu::CoreId::MediaEngine) {
  media_engine_.runnable = false;
}

LoaderLoadResult LoaderInterpreterSession::load_icache_entry(
    const std::string& artifact_path) {
  if (loaded_ != nullptr) {
    return {LoaderLoadStatus::AlreadyLoaded,
            "loader session accepts one sealed PRX image"};
  }
  const auto manifest = registered_icache_entry_manifest();
  const auto validation = validate_prx_entry_manifest(manifest);
  if (!validation.valid()) {
    return {LoaderLoadStatus::ManifestRejected, validation.detail};
  }
  if (profile_.identity().machine_profile_digest.lower_hex() !=
      manifest.machine_profile_digest) {
    return {LoaderLoadStatus::ManifestRejected,
            "locked machine profile does not match PRX entry manifest"};
  }

  std::string detail;
  const auto bytes = read_exact_file(artifact_path, manifest.artifact_size, detail);
  if (!bytes.has_value()) return {LoaderLoadStatus::ArtifactRejected, detail};
  if (crypto::sha256(*bytes).lower_hex() != manifest.artifact_sha256) {
    return {LoaderLoadStatus::ArtifactRejected,
            "PRX artifact SHA-256 does not match the registered manifest"};
  }

  baremetal::LoadedPrx loaded;
  try {
    loaded = baremetal::PrxImage::parse(*bytes, manifest.relocation_dialect)
                 .load(manifest.load_address);
  } catch (const baremetal::FormatError& error) {
    return {LoaderLoadStatus::PrxRejected,
            std::string("PRX parse or relocation rejected: ") + error.what()};
  } catch (const std::exception& error) {
    return {LoaderLoadStatus::HostFailure,
            std::string("host failure while loading PRX: ") + error.what()};
  }
  const auto identity = baremetal::relocated_prx_image_identity(loaded);
  if (!identity.succeeded() || identity.digest != manifest.relocated_image_digest) {
    return {LoaderLoadStatus::RelocatedIdentityRejected,
            "PRX relocated-image identity does not match the registered manifest"};
  }
  if (loaded.entry != manifest.load_address + manifest.elf_entry_offset ||
      !executable_entry(loaded, loaded.entry)) {
    return {LoaderLoadStatus::EntryRejected,
            "PRX ELF entry does not match a file-backed executable manifest entry"};
  }

  auto memory = std::make_shared<memory::MachineMemory>(profile_);
  std::shared_ptr<loadcore::MemoryAdapter> adapter;
  try {
    adapter = loadcore::MemoryAdapter::create(memory);
    adapter->attach(loaded);
    adapter->seal();
  } catch (const std::exception& error) {
    return {LoaderLoadStatus::InstallationRejected,
            std::string("PRX attachment rejected: ") + error.what()};
  }

  cpu::CpuState main(cpu::CoreId::Main, loaded.entry, cpu::EntryContext::PspProcess);
  main.write_gpr(4U, manifest.initial_a0);
  main.write_gpr(5U, manifest.initial_a1);
  main.write_gpr(29U, manifest.initial_sp);
  main.write_gpr(31U, manifest.initial_ra);
  main.provenance = manifest.provenance;
  cpu::CpuState media_engine(cpu::CoreId::MediaEngine);
  media_engine.runnable = false;

  memory_ = std::move(memory);
  adapter_ = std::move(adapter);
  loaded_ = std::make_unique<baremetal::LoadedPrx>(std::move(loaded));
  main_ = std::move(main);
  media_engine_ = std::move(media_engine);
  retired_instructions_ = 0U;
  boundary_pending_ = false;
  import_.reset();
  return {LoaderLoadStatus::Ready, {}};
}

LoaderRunReport LoaderInterpreterSession::report(const LoaderRunStatus status,
                                                 std::string detail) const {
  LoaderRunReport result;
  result.status = status;
  result.retired_instructions = retired_instructions_;
  result.cycle = scheduler_.cycle();
  result.main = main_;
  result.import = import_;
  result.detail = std::move(detail);
  if (memory_ != nullptr) {
    result.memory_digest = memory_->cosim_checkpoint().aggregate_digest.lower_hex();
  }
  return result;
}

LoaderRunReport LoaderInterpreterSession::run_until_external_boundary(
    const std::size_t instruction_watchdog, cpu::SchedulerHooks* const hooks) {
  if (loaded_ == nullptr || memory_ == nullptr || adapter_ == nullptr) {
    return report(LoaderRunStatus::NoInput, "no sealed PRX image loaded");
  }
  if (boundary_pending_) {
    return report(LoaderRunStatus::BoundaryPending,
                  "external import boundary is pending and was not serviced");
  }
  baremetal::PrxImportBoundary boundary(*loaded_);
  RejectingSchedulerHooks rejecting_hooks;
  auto* const effective_hooks = hooks == nullptr ? &rejecting_hooks : hooks;
  try {
    auto summary = scheduler_.run(main_, media_engine_, *memory_, interpreter_,
                                  instruction_watchdog, timing_, effective_hooks,
                                  &boundary);
    retired_instructions_ += summary.instructions;
    // A scheduler budget is charged on retirement. If the final retirement
    // lands exactly on an import stub, make the next pre-instruction boundary
    // observation without granting another guest retirement. The direct
    // predicate is used only to avoid a speculative extra instruction; the
    // scheduler still records the authoritative observation below.
    if (summary.reason == cpu::StopReason::InstructionBudget &&
        boundary.stop_before(cpu::CoreId::Main, main_)) {
      summary = scheduler_.run(main_, media_engine_, *memory_, interpreter_,
                               1U, timing_, effective_hooks, &boundary);
      retired_instructions_ += summary.instructions;
    }
    switch (summary.reason) {
      case cpu::StopReason::InstructionBoundary: {
        const auto* library = boundary.library();
        if (summary.boundary_core != cpu::CoreId::Main || library == nullptr) {
          return report(LoaderRunStatus::BoundaryRejected,
                        "scheduler reported an unresolvable external boundary");
        }
        import_ = ImportStop{library->name, library->version, boundary.function_index(),
                             boundary.function_nid(), main_.pc};
        boundary_pending_ = true;
        const auto manifest = registered_icache_entry_manifest();
        if (retired_instructions_ != manifest.boundary_instruction_count ||
            !same_import(*import_, manifest)) {
          return report(LoaderRunStatus::BoundaryRejected,
                        "observed import boundary does not match the manifest");
        }
        return report(LoaderRunStatus::ImportBoundary,
                      "stopped before the registered external import");
      }
      case cpu::StopReason::InstructionBudget:
        return report(LoaderRunStatus::WatchdogExpired,
                      "deterministic instruction watchdog expired");
      case cpu::StopReason::CpuFault:
        return report(LoaderRunStatus::CpuFault, main_.fault.message);
      case cpu::StopReason::NoRunnableCpu:
        return report(LoaderRunStatus::NoRunnableCpu,
                      "all CPU contexts became unrunnable");
      case cpu::StopReason::BarrierRejected:
        return report(LoaderRunStatus::SchedulerRejected,
                      "scheduler rejected a pending event or interrupt boundary");
    }
  } catch (const std::exception& error) {
    return report(LoaderRunStatus::HostFailure,
                  std::string("host failure while executing PRX entry: ") + error.what());
  }
  return report(LoaderRunStatus::HostFailure, "scheduler returned an unknown stop reason");
}

LoaderImportServiceResult LoaderInterpreterSession::service_pending_import(
    const LoaderImportServiceRequest& request) {
  LoaderImportServiceResult result;
  result.main = main_;
  result.import = import_;
  if (!boundary_pending_ || !import_.has_value()) {
    result.status = LoaderImportServiceStatus::NoPendingImport;
    result.detail = "no external import boundary is pending";
    return result;
  }
  const auto& pending = *import_;
  if (request.library != pending.library || request.nid != pending.nid ||
      request.stub_pc != pending.stub_pc || main_.pc != pending.stub_pc) {
    result.status = LoaderImportServiceStatus::ImportMismatch;
    result.detail = "pending external import does not match the service request";
    return result;
  }

  const auto return_pc = main_.read_gpr(31U);
  main_.write_gpr(2U, request.return_value);
  main_.pc = return_pc;
  main_.next_pc = return_pc + 4U;
  main_.in_delay_slot = false;
  main_.delay_slot_owner_pc = 0U;
  boundary_pending_ = false;
  import_.reset();

  result.status = LoaderImportServiceStatus::Serviced;
  result.main = main_;
  result.import.reset();
  result.detail = "serviced the pending external import boundary";
  return result;
}

LoaderImportServiceResult
LoaderInterpreterSession::service_pending_display_import() {
  LoaderImportServiceResult result;
  result.main = main_;
  result.import = import_;
  if (!boundary_pending_ || !import_.has_value()) {
    result.status = LoaderImportServiceStatus::NoPendingImport;
    result.detail = "no external import boundary is pending";
    return result;
  }
  if (memory_ == nullptr) {
    result.status = LoaderImportServiceStatus::ImportMismatch;
    result.detail = "pending import has no session-owned memory";
    return result;
  }

  const DisplayImportCall call{import_->library, import_->nid};
  if (!display_import_supported(call)) {
    result.status = LoaderImportServiceStatus::ImportMismatch;
    result.detail = "pending external import is not a supported display import";
    return result;
  }

  const auto display_result =
      service_display_import(call, main_, *memory_, display_);
  return service_pending_import(
      {import_->library, import_->nid, import_->stub_pc,
       display_result.return_value});
}

void LoaderInterpreterSession::schedule(const std::uint64_t deadline,
                                        const cpu::CoreId target,
                                        const std::uint32_t kind,
                                        const std::uint64_t payload) {
  scheduler_.schedule(deadline, target, kind, payload);
}

const cpu::CpuState& LoaderInterpreterSession::main_state() const noexcept {
  return main_;
}

const cpu::CpuState& LoaderInterpreterSession::media_engine_state() const noexcept {
  return media_engine_;
}

std::optional<LoadedPrxInspection>
LoaderInterpreterSession::inspect_loaded_image() const noexcept {
  if (loaded_ == nullptr || adapter_ == nullptr) return std::nullopt;
  LoadedPrxInspection result;
  result.segment_count = loaded_->segments.size();
  if (!loaded_->segments.empty()) {
    const auto& first = loaded_->segments.front();
    result.first_segment_runtime_address = first.runtime_address;
    result.first_segment_size = first.attached_size;
  }
  result.offline_bytes_relinquished =
      !loaded_->segments.empty() &&
      std::all_of(loaded_->segments.begin(), loaded_->segments.end(),
                  [](const baremetal::LoadedSegment& segment) {
                    return segment.bytes.empty() && segment.attached_size != 0U;
                  });
  result.attachment_sealed = adapter_->sealed();
  result.attachment_callback_faulted = adapter_->callback_faulted();
  return result;
}

}  // namespace psprecomp::runtime
