#include "dynamic_prx_admission.hpp"

#include "prx_image_identity.hpp"
#include "prx_loader.hpp"
#include "sha256.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace psprecomp::loadcore {
namespace {

constexpr char kSchema[] = "psprecomp.dynamic-no-import-prx.v1";
constexpr char kManifestId[] = "psprecomp/m4a/lifecycle-v1";
constexpr char kArtifactId[] = "psprecomp/m4a/lifecycle.prx";
constexpr std::uint64_t kArtifactSize = 1510U;
constexpr char kArtifactSha256[] =
    "39f1cb23b4793fa86c818a3e01983cf2b41a6d4eac37d3caa0a6254e9a846552";
constexpr std::uint32_t kLoadAddress = 0x08804000U;
constexpr std::uint32_t kEntryOffset = 0U;
// This is the loader's canonical identity (segments, runtime addresses, flags,
// file extents, and relocated bytes), not the fixture verifier's deliberately
// narrower normalized-byte digest.
constexpr char kRelocatedImageDigest[] =
    "sha256:relocated-image-v1:"
    "e1d79b3e86b3c6b5c26a9e07ff58e93388a6d82a25d02d459e3ec517e70c93d8";
constexpr char kProfileDigest[] =
    "6455c6dac80a433559beb42b43ca85fddbcf243f12acbb9213980e62d6bd787d";

constexpr char kFramebufferManifestId[] = "psprecomp/m4a/framebuffer-blit-v1";
constexpr char kFramebufferArtifactId[] = "psprecomp/m4a/framebuffer_blit.prx";
constexpr std::uint64_t kFramebufferArtifactSize = 1614U;
constexpr char kFramebufferArtifactSha256[] =
    "d84fad4e3def9511174cb544a76dc8ca0ede7cd38b06031a2598d0cdf4919188";
constexpr std::uint32_t kFramebufferEntryOffset = 8U;
constexpr std::uint32_t kFramebufferBoundaryOffset = 0U;
// Filled from the loader's domain-separated segment identity, not the fixture
// verifier's normalized ELF byte digest.
constexpr char kFramebufferRelocatedImageDigest[] =
    "sha256:relocated-image-v1:"
    "f325bb79d603095631b55570d43fdfa9954ba5591743750f1825536b364dda60";

const LifecyclePrxManifest& canonical_manifest() {
  static const LifecyclePrxManifest manifest{
      kSchema, kManifestId, kArtifactId, kArtifactSize, kArtifactSha256,
      kLoadAddress, kEntryOffset, kRelocatedImageDigest, kProfileDigest};
  return manifest;
}

const FramebufferPrxManifest& canonical_framebuffer_manifest() {
  static const FramebufferPrxManifest manifest{
      kSchema, kFramebufferManifestId, kFramebufferArtifactId,
      kFramebufferArtifactSize, kFramebufferArtifactSha256, kLoadAddress,
      kFramebufferEntryOffset, kFramebufferBoundaryOffset,
      kFramebufferRelocatedImageDigest, kProfileDigest};
  return manifest;
}

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
thread_local std::optional<LifecyclePrxTestMutation> lifecycle_test_mutation;
#endif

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

std::vector<std::uint8_t> read_exact(const std::string& path,
                                     const std::uint64_t expected_size) {
  std::error_code error;
  if (std::filesystem::file_size(path, error) != expected_size || error ||
      expected_size > std::numeric_limits<std::size_t>::max()) {
    return {};
  }
  std::ifstream stream(path, std::ios::binary);
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(expected_size));
  stream.read(reinterpret_cast<char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
  if (!stream || stream.peek() != std::ifstream::traits_type::eof()) return {};
  return bytes;
}

}  // namespace

LifecyclePrxManifest registered_lifecycle_prx_manifest() {
  return canonical_manifest();
}

bool validate_lifecycle_prx_manifest(
    const LifecyclePrxManifest& manifest) noexcept {
  const auto& expected = canonical_manifest();
  return manifest.schema == expected.schema &&
         manifest.manifest_id == expected.manifest_id &&
         manifest.artifact_id == expected.artifact_id &&
         manifest.artifact_size == expected.artifact_size &&
         manifest.artifact_sha256 == expected.artifact_sha256 &&
         manifest.load_address == expected.load_address &&
         manifest.entry_offset == expected.entry_offset &&
         manifest.relocated_image_digest == expected.relocated_image_digest &&
         manifest.machine_profile_digest == expected.machine_profile_digest;
}

FramebufferPrxManifest registered_framebuffer_blit_prx_manifest() {
  return canonical_framebuffer_manifest();
}

bool validate_framebuffer_blit_prx_manifest(
    const FramebufferPrxManifest& manifest) noexcept {
  const auto& expected = canonical_framebuffer_manifest();
  return manifest.schema == expected.schema &&
         manifest.manifest_id == expected.manifest_id &&
         manifest.artifact_id == expected.artifact_id &&
         manifest.artifact_size == expected.artifact_size &&
         manifest.artifact_sha256 == expected.artifact_sha256 &&
         manifest.load_address == expected.load_address &&
         manifest.entry_offset == expected.entry_offset &&
         manifest.boundary_offset == expected.boundary_offset &&
         manifest.relocated_image_digest == expected.relocated_image_digest &&
         manifest.machine_profile_digest == expected.machine_profile_digest;
}

DynamicPrxAdmissionResult admit_lifecycle_prx(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    cpu::SchedulerQuiescenceReceipt& receipt, const std::string& artifact_path) {
  const auto& manifest = canonical_manifest();
  if (!validate_lifecycle_prx_manifest(manifest)) {
    return {DynamicPrxAdmissionStatus::IdentityRejected,
            "registered lifecycle manifest no longer self-validates", {}};
  }
  const auto bytes = read_exact(artifact_path, manifest.artifact_size);
  if (bytes.empty() || crypto::sha256(bytes).lower_hex() !=
                           manifest.artifact_sha256) {
    return {DynamicPrxAdmissionStatus::ArtifactRejected,
            "lifecycle PRX raw artifact identity does not match its manifest", {}};
  }
  baremetal::LoadedPrx loaded;
  try {
    loaded = baremetal::PrxImage::parse(bytes).load(manifest.load_address);
  } catch (const baremetal::FormatError& error) {
    return {DynamicPrxAdmissionStatus::PrxRejected,
            std::string("lifecycle PRX parse or relocation rejected: ") +
                error.what(),
            {}};
  } catch (const std::exception& error) {
    return {DynamicPrxAdmissionStatus::HostFailure,
            std::string("host failure while parsing lifecycle PRX: ") +
                error.what(),
            {}};
  }
#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
  if (lifecycle_test_mutation == LifecyclePrxTestMutation::RelocatedIdentity &&
      !loaded.segments.empty() && !loaded.segments.front().bytes.empty()) {
    loaded.segments.front().bytes.front() ^= 0x01U;
  }
#endif
  const auto identity = baremetal::relocated_prx_image_identity(loaded);
  if (!identity.succeeded() || identity.digest != manifest.relocated_image_digest) {
    return {DynamicPrxAdmissionStatus::IdentityRejected,
            "lifecycle PRX canonical relocated identity does not match its manifest: " +
                identity.digest,
            {}};
  }
  if (!loaded.imports.empty()) {
    return {DynamicPrxAdmissionStatus::ImportRejected,
            "lifecycle PRX contains imports and cannot use the no-import route", {}};
  }
  if (loaded.entry != manifest.load_address + manifest.entry_offset ||
      !executable_entry(loaded, loaded.entry)) {
    return {DynamicPrxAdmissionStatus::EntryRejected,
            "lifecycle PRX entry is not the manifest-pinned executable entry", {}};
  }
#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
  if (lifecycle_test_mutation == LifecyclePrxTestMutation::SegmentRange &&
      !loaded.segments.empty()) {
    loaded.segments.front().runtime_address = 0xffffffffU;
  }
#endif
  memory::PostSealModuleRequest request;
  request.module_id = manifest.artifact_id;
  request.raw_artifact_sha256 = manifest.artifact_sha256;
  request.relocated_image_digest = identity.digest;
  request.machine_profile_digest = manifest.machine_profile_digest;
  request.segments.reserve(loaded.segments.size());
  for (const auto& segment : loaded.segments) {
    request.segments.push_back({segment.runtime_address, segment.bytes});
  }
  memory::PostSealModuleResult memory_result;
  try {
    memory_result = memory.admit_post_seal_module(
        scheduler, receipt, main, media_engine, request, loaded.entry);
  } catch (const std::exception& error) {
    return {DynamicPrxAdmissionStatus::HostFailure,
            std::string("host failure while admitting lifecycle PRX: ") +
                error.what(),
            {}};
  }
  if (!memory_result.admitted()) {
    return {DynamicPrxAdmissionStatus::MemoryRejected,
            "lifecycle PRX admission was rejected by authoritative memory",
            std::move(memory_result)};
  }
  return {DynamicPrxAdmissionStatus::Admitted, {}, std::move(memory_result)};
}

DynamicPrxAdmissionResult admit_framebuffer_blit_prx(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    cpu::SchedulerQuiescenceReceipt& receipt, const std::string& artifact_path) {
  const auto& manifest = canonical_framebuffer_manifest();
  if (!validate_framebuffer_blit_prx_manifest(manifest)) {
    return {DynamicPrxAdmissionStatus::IdentityRejected,
            "registered framebuffer manifest no longer self-validates", {}};
  }
  const auto bytes = read_exact(artifact_path, manifest.artifact_size);
  if (bytes.empty() || crypto::sha256(bytes).lower_hex() != manifest.artifact_sha256) {
    return {DynamicPrxAdmissionStatus::ArtifactRejected,
            "framebuffer PRX raw artifact identity does not match its manifest", {}};
  }
  baremetal::LoadedPrx loaded;
  try {
    loaded = baremetal::PrxImage::parse(bytes).load(manifest.load_address);
  } catch (const baremetal::FormatError& error) {
    return {DynamicPrxAdmissionStatus::PrxRejected,
            std::string("framebuffer PRX parse or relocation rejected: ") + error.what(), {}};
  } catch (const std::exception& error) {
    return {DynamicPrxAdmissionStatus::HostFailure,
            std::string("host failure while parsing framebuffer PRX: ") + error.what(), {}};
  }
  const auto identity = baremetal::relocated_prx_image_identity(loaded);
  if (!identity.succeeded() || identity.digest != manifest.relocated_image_digest) {
    return {DynamicPrxAdmissionStatus::IdentityRejected,
            "framebuffer PRX canonical relocated identity does not match its manifest: " +
                identity.digest, {}};
  }
  if (!loaded.imports.empty()) {
    return {DynamicPrxAdmissionStatus::ImportRejected,
            "framebuffer PRX contains imports and cannot use the no-import route", {}};
  }
  const auto expected_entry = manifest.load_address + manifest.entry_offset;
  if (loaded.entry != expected_entry || !executable_entry(loaded, loaded.entry)) {
    return {DynamicPrxAdmissionStatus::EntryRejected,
            "framebuffer PRX entry is not the manifest-pinned executable entry", {}};
  }
  memory::PostSealModuleRequest request;
  request.module_id = manifest.artifact_id;
  request.raw_artifact_sha256 = manifest.artifact_sha256;
  request.relocated_image_digest = identity.digest;
  request.machine_profile_digest = manifest.machine_profile_digest;
  request.segments.reserve(loaded.segments.size());
  for (const auto& segment : loaded.segments) {
    request.segments.push_back({segment.runtime_address, segment.bytes});
  }
  memory::PostSealModuleResult memory_result;
  try {
    memory_result = memory.admit_post_seal_module(
        scheduler, receipt, main, media_engine, request, loaded.entry);
  } catch (const std::exception& error) {
    return {DynamicPrxAdmissionStatus::HostFailure,
            std::string("host failure while admitting framebuffer PRX: ") + error.what(), {}};
  }
  if (!memory_result.admitted()) {
    return {DynamicPrxAdmissionStatus::MemoryRejected,
            "framebuffer PRX admission was rejected by authoritative memory",
            std::move(memory_result)};
  }
  return {DynamicPrxAdmissionStatus::Admitted, {}, std::move(memory_result)};
}

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
DynamicPrxAdmissionResult admit_lifecycle_prx_for_test(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    cpu::SchedulerQuiescenceReceipt& receipt, const std::string& artifact_path,
    const LifecyclePrxTestMutation mutation) {
  if (lifecycle_test_mutation.has_value()) {
    return {DynamicPrxAdmissionStatus::HostFailure,
            "nested lifecycle test mutation is forbidden", {}};
  }
  lifecycle_test_mutation = mutation;
  struct ResetMutation final {
    ~ResetMutation() { lifecycle_test_mutation.reset(); }
  } reset_mutation;
  const auto result = admit_lifecycle_prx(memory, scheduler, main, media_engine,
                                          receipt, artifact_path);
  return result;
}
#endif

}  // namespace psprecomp::loadcore
