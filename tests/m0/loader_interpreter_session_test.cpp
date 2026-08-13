#include "loader_interpreter_session.hpp"
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

namespace pr = psprecomp::runtime;

constexpr std::uint32_t kCreateThreadStub = 0x08816cbcU;
constexpr std::uint32_t kCreateThreadNid = 0x446d8de6U;

void require(const bool condition, const std::string& detail) {
  if (!condition) throw std::runtime_error(detail);
}

class MutatedArtifact final {
 public:
  explicit MutatedArtifact(const std::string& source) {
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    path_ = std::filesystem::temp_directory_path() /
            ("psprecomp-icache-mutation-" + std::to_string(nonce) + ".prx");
    std::filesystem::copy_file(source, path_,
                               std::filesystem::copy_options::overwrite_existing);
    std::fstream stream(path_, std::ios::binary | std::ios::in | std::ios::out);
    require(static_cast<bool>(stream), "could not open copied PRX mutation");
    stream.seekg(0x200U);
    char byte = 0;
    stream.read(&byte, 1);
    require(static_cast<bool>(stream), "could not read PRX mutation byte");
    stream.seekp(0x200U);
    byte = static_cast<char>(static_cast<unsigned char>(byte) ^ 1U);
    stream.write(&byte, 1);
    require(static_cast<bool>(stream), "could not write PRX mutation byte");
  }

  ~MutatedArtifact() {
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
  }

  [[nodiscard]] std::string path() const { return path_.string(); }

 private:
  std::filesystem::path path_;
};

void test_manifest_rejections() {
  const auto valid = pr::registered_icache_entry_manifest();
  require(pr::validate_prx_entry_manifest(valid).valid(),
          "registered icache entry manifest was not valid");

  const auto require_rejection = [&valid](const auto& mutate,
                                           const pr::ManifestValidationStatus expected,
                                           const std::string& detail) {
    auto changed = valid;
    mutate(changed);
    require(pr::validate_prx_entry_manifest(changed).status == expected, detail);
  };
  require_rejection([](auto& manifest) { manifest.artifact_sha256[0] = '0'; },
                    pr::ManifestValidationStatus::RawIdentityRejected,
                    "raw artifact manifest mutation was accepted");
  require_rejection(
      [](auto& manifest) { manifest.relocated_image_digest.push_back('0'); },
      pr::ManifestValidationStatus::RelocatedIdentityRejected,
      "relocated image manifest mutation was accepted");
  require_rejection(
      [](auto& manifest) { manifest.machine_profile_digest.push_back('0'); },
      pr::ManifestValidationStatus::ProfileRejected,
      "machine profile manifest mutation was accepted");
  require_rejection([](auto& manifest) { ++manifest.elf_entry_offset; },
                    pr::ManifestValidationStatus::EntryRejected,
                    "entry manifest mutation was accepted");
  require_rejection([](auto& manifest) { manifest.provenance.edge += " stale"; },
                    pr::ManifestValidationStatus::ProvenanceRejected,
                    "provenance manifest mutation was accepted");
  require_rejection([](auto& manifest) { ++manifest.boundary_nid; },
                    pr::ManifestValidationStatus::BoundaryRejected,
                    "boundary manifest mutation was accepted");
}

void test_raw_artifact_rejection() {
  MutatedArtifact mutated(PSP_ICACHE_PRX);
  pr::LoaderInterpreterSession session;
  const auto result = session.load_icache_entry(mutated.path());
  require(result.status == pr::LoaderLoadStatus::ArtifactRejected &&
              !session.inspect_loaded_image().has_value() &&
              session.run_until_external_boundary(1U).status ==
                  pr::LoaderRunStatus::NoInput,
          "mutated raw PRX reached a loader-owned runtime state");
}

void test_scheduler_rejection() {
  pr::LoaderInterpreterSession session;
  require(session.load_icache_entry(PSP_ICACHE_PRX).ready(),
          "could not load sealed PRX for scheduler rejection");
  const auto before = session.main_state();
  session.schedule(0U, psprecomp::cpu::CoreId::Main, 1U);
  const auto rejected = session.run_until_external_boundary(1U);
  require(rejected.status == pr::LoaderRunStatus::SchedulerRejected &&
              rejected.retired_instructions == 0U && rejected.main.pc == before.pc &&
              rejected.main.next_pc == before.next_pc,
          "scheduler rejection was not a distinct pre-effect runtime stop");
}

void test_pending_import_service_rejections() {
  pr::LoaderInterpreterSession session;
  const auto no_pending = session.service_pending_import(
      {"ThreadManForUser", kCreateThreadNid, kCreateThreadStub, 0U});
  require(no_pending.status == pr::LoaderImportServiceStatus::NoPendingImport,
          "service without a pending import was accepted");
  const auto no_pending_display = session.service_pending_display_import();
  require(no_pending_display.status ==
              pr::LoaderImportServiceStatus::NoPendingImport,
          "display service without a pending import was accepted");

  require(session.load_icache_entry(PSP_ICACHE_PRX).ready(),
          "could not load sealed PRX for import-service rejection");
  const auto boundary = session.run_until_external_boundary(31U);
  require(boundary.status == pr::LoaderRunStatus::ImportBoundary &&
              boundary.import.has_value(),
          "import-service rejection setup did not reach the boundary");
  const auto before = boundary.main;
  const auto mismatch = session.service_pending_import(
      {"sceDisplay", kCreateThreadNid, kCreateThreadStub, 0U});
  require(mismatch.status == pr::LoaderImportServiceStatus::ImportMismatch &&
              mismatch.main.pc == before.pc &&
              mismatch.main.next_pc == before.next_pc,
          "mismatched import service changed CPU state");
  const auto display_mismatch = session.service_pending_display_import();
  require(display_mismatch.status ==
              pr::LoaderImportServiceStatus::ImportMismatch &&
              display_mismatch.main.pc == before.pc &&
              display_mismatch.main.next_pc == before.next_pc &&
              display_mismatch.main.read_gpr(2U) == before.read_gpr(2U),
          "display dispatcher changed state for a non-display pending import");
  const auto still_pending = session.run_until_external_boundary(1U);
  require(still_pending.status == pr::LoaderRunStatus::BoundaryPending &&
              still_pending.main.pc == before.pc &&
              still_pending.main.next_pc == before.next_pc,
          "mismatched import service cleared the pending boundary");
}

void test_loader_owned_entry() {
  pr::LoaderInterpreterSession session;
  require(session.run_until_external_boundary(1U).status == pr::LoaderRunStatus::NoInput,
          "run before PRX load did not fail closed");
  require(session.load_icache_entry(PSP_ICACHE_PRX).ready(),
          "loader-owned PRX entry preparation failed");
  require(session.load_icache_entry(PSP_ICACHE_PRX).status ==
              pr::LoaderLoadStatus::AlreadyLoaded,
          "session accepted a second PRX installation");

  const auto inspection = session.inspect_loaded_image();
  require(inspection.has_value() && inspection->segment_count == 1U &&
              inspection->first_segment_runtime_address == 0x08804000U &&
              inspection->first_segment_size == 0x1c388U &&
              inspection->offline_bytes_relinquished,
          "loaded PRX did not relinquish offline bytes to authoritative memory");
  require(inspection->attachment_sealed && !inspection->attachment_callback_faulted,
          "loaded PRX was not sealed through the LoadCore memory adapter");

  const auto short_run = session.run_until_external_boundary(30U);
  require(short_run.status == pr::LoaderRunStatus::WatchdogExpired &&
              short_run.retired_instructions == 30U && !short_run.import.has_value(),
          "N-1 watchdog did not stop before the registered import");
  const auto boundary = session.run_until_external_boundary(1U);
  require(boundary.status == pr::LoaderRunStatus::ImportBoundary &&
              boundary.retired_instructions == 31U && boundary.import.has_value() &&
              boundary.import->library == "ThreadManForUser" &&
              boundary.import->function_index == 9U &&
              boundary.import->nid == kCreateThreadNid &&
              boundary.import->stub_pc == kCreateThreadStub &&
              boundary.main.pc == kCreateThreadStub && !boundary.main.in_delay_slot &&
              boundary.main.read_gpr(31U) == 0x08804154U &&
              boundary.main.read_gpr(4U) == 0x08816fa0U &&
              boundary.main.read_gpr(5U) == 0x08804000U &&
              boundary.main.read_gpr(6U) == 32U &&
              boundary.main.read_gpr(7U) == 0x00040000U &&
              boundary.main.read_gpr(9U) == 0U &&
              boundary.main.provenance.post_relocation_digest ==
                  pr::registered_icache_entry_manifest().relocated_image_digest &&
              boundary.memory_digest.size() == 64U,
          "real PRX entry did not stop at the exact unserviced import: status=" +
              std::to_string(static_cast<unsigned int>(boundary.status)) +
              " retired=" + std::to_string(boundary.retired_instructions) +
              " pc=" + std::to_string(boundary.main.pc) +
              " detail=" + boundary.detail);

  const auto pending = session.run_until_external_boundary(1U);
  require(pending.status == pr::LoaderRunStatus::BoundaryPending &&
              pending.retired_instructions == boundary.retired_instructions &&
              pending.main.pc == boundary.main.pc &&
              pending.memory_digest == boundary.memory_digest,
          "runtime re-entered or serviced an external import boundary");

}

void test_pending_import_service_returns_to_guest_ra() {
  pr::LoaderInterpreterSession session;
  require(session.load_icache_entry(PSP_ICACHE_PRX).ready(),
          "could not load sealed PRX for import service");
  const auto boundary = session.run_until_external_boundary(31U);
  require(boundary.status == pr::LoaderRunStatus::ImportBoundary &&
              boundary.import.has_value() &&
              boundary.import->library == "ThreadManForUser" &&
              boundary.import->nid == kCreateThreadNid &&
              boundary.main.pc == kCreateThreadStub &&
              boundary.main.read_gpr(31U) == 0x08804154U,
          "import service setup did not reach the expected CreateThread boundary");

  constexpr std::uint32_t kSyntheticThreadId = 0x1234U;
  const auto serviced = session.service_pending_import(
      {"ThreadManForUser", kCreateThreadNid, kCreateThreadStub,
       kSyntheticThreadId});
  require(serviced.status == pr::LoaderImportServiceStatus::Serviced &&
              !serviced.import.has_value() &&
              serviced.main.read_gpr(2U) == kSyntheticThreadId &&
              serviced.main.pc == boundary.main.read_gpr(31U) &&
              serviced.main.next_pc == boundary.main.read_gpr(31U) + 4U &&
              !serviced.main.in_delay_slot &&
              serviced.main.delay_slot_owner_pc == 0U,
          "serviced import did not publish the PSP return frontier");

  const auto resumed = session.run_until_external_boundary(1U);
  require(resumed.status != pr::LoaderRunStatus::BoundaryPending &&
              resumed.retired_instructions >= boundary.retired_instructions,
          "serviced import did not clear the pending boundary for resumed run");
}

}  // namespace

int main() {
  try {
    test_manifest_rejections();
    test_raw_artifact_rejection();
    test_scheduler_rejection();
    test_pending_import_service_rejections();
    test_loader_owned_entry();
    test_pending_import_service_returns_to_guest_ra();
    std::cout << "loader interpreter session passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "loader interpreter session failed: " << error.what() << '\n';
    return 1;
  }
}
