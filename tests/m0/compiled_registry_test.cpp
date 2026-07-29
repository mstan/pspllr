#include "compiled_registry.hpp"
#include "compiled_successors.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;

constexpr std::uint32_t kFramebuffer = 0x08001000U;
constexpr std::uint32_t kBranch = kFramebuffer + 16U;
constexpr std::uint32_t kDelay = kFramebuffer + 20U;
constexpr std::uint32_t kFallthrough = kFramebuffer + 24U;
constexpr std::uint32_t kStoreBurst = 0x08002000U;
constexpr std::uint32_t kSuccessorSource = 0x08003000U;
constexpr std::uint32_t kSuccessorTarget = 0x08004000U;

void check(const bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

pcpu::ExecutionProvenance provenance(const std::uint64_t epoch = 7U) {
  return {"fixture-module", "fixture-segment", "fixture-edge",
          "sha256:fixture", "fixture-writer", epoch};
}

pdispatch::CompiledArtifactSpec framebuffer_artifact() {
  pdispatch::CompiledArtifactSpec artifact;
  artifact.artifact_id = "framebuffer";
  artifact.core = pcpu::CoreId::Main;
  artifact.provenance = provenance();
  artifact.code_spans = {{kFramebuffer, kFallthrough}};
  artifact.entries = {
      {101U, kFramebuffer, kFramebuffer + 4U, 0U, false},
      {102U, kDelay, kFramebuffer, kBranch, true},
      {103U, kDelay, kFallthrough, kBranch, true},
  };
  return artifact;
}

pdispatch::CompiledArtifactSpec store_burst_artifact() {
  pdispatch::CompiledArtifactSpec artifact;
  artifact.artifact_id = "store-burst";
  artifact.core = pcpu::CoreId::Main;
  artifact.provenance = provenance();
  artifact.code_spans = {{kStoreBurst + 8U, kStoreBurst + 16U},
                         {kStoreBurst, kStoreBurst + 8U}};
  artifact.entries = {{201U, kStoreBurst, kStoreBurst + 4U, 0U, false}};
  return artifact;
}

std::vector<pdispatch::CompiledArtifactSpec> fixture_specs() {
  return {framebuffer_artifact(), store_burst_artifact()};
}

pcpu::CpuState normal_state(const std::uint32_t pc = kFramebuffer) {
  pcpu::CpuState state(pcpu::CoreId::Main, pc);
  state.provenance = provenance();
  return state;
}

pcpu::CpuState delay_state(const std::uint32_t destination) {
  auto state = normal_state(kDelay);
  state.next_pc = destination;
  state.in_delay_slot = true;
  state.delay_slot_owner_pc = kBranch;
  return state;
}

void check_found(const pdispatch::CompiledBlockRegistry& registry,
                 const pcpu::CpuState& state,
                 const pdispatch::CompiledImplementationId expected,
                 const char* message) {
  const auto selected = registry.select(state);
  check(selected.status == pdispatch::CompiledSelectionStatus::Found &&
            selected.implementation_id == expected && selected.found(),
        message);
}

template <typename Mutator>
void expect_build_error(const pdispatch::RegistryBuildErrorKind expected,
                        Mutator mutate, const char* message) {
  auto specs = fixture_specs();
  mutate(specs);
  try {
    pdispatch::CompiledBlockRegistry registry(std::move(specs));
    static_cast<void>(registry);
  } catch (const pdispatch::RegistryBuildError& error) {
    check(error.kind() == expected, message);
    return;
  }
  throw std::runtime_error(message);
}

void exact_routes_and_canonicalization() {
  pdispatch::CompiledBlockRegistry registry(fixture_specs());
  check(registry.artifact_count() == 2U && registry.entry_count() == 4U,
        "registry counts changed");
  check(registry.artifact_at(1U) != nullptr &&
            registry.artifact_at(1U)->code_spans.size() == 2U &&
            registry.artifact_at(1U)->code_spans[0].begin == kStoreBurst &&
            registry.artifact_at(1U)->code_spans[1].begin ==
                kStoreBurst + 8U &&
            registry.artifact_at(2U) == nullptr,
        "adjacent spans were rejected, unsorted, or exposed out of range");
  check_found(registry, normal_state(), 101U, "normal entry did not select");
  check_found(registry, delay_state(kFramebuffer), 102U,
              "taken delay entry did not select");
  check_found(registry, delay_state(kFallthrough), 103U,
              "fallthrough delay entry did not select");
  check_found(registry, normal_state(kStoreBurst), 201U,
              "store-burst entry did not select");

  auto reversed = fixture_specs();
  std::reverse(reversed.begin(), reversed.end());
  for (auto& artifact : reversed) {
    std::reverse(artifact.entries.begin(), artifact.entries.end());
    std::reverse(artifact.code_spans.begin(), artifact.code_spans.end());
  }
  pdispatch::CompiledBlockRegistry reordered(std::move(reversed));
  check(reordered.artifact_at(0U) != nullptr &&
            reordered.artifact_at(1U) != nullptr &&
            reordered.artifact_at(0U)->artifact_id == "framebuffer" &&
            reordered.artifact_at(1U)->artifact_id == "store-burst",
        "canonical artifact order depends on registration order");
  check_found(reordered, delay_state(kFallthrough), 103U,
              "canonicalized route selection changed");
}

void selection_rejects_identity_and_frontier_drift() {
  pdispatch::CompiledBlockRegistry registry(fixture_specs());

  auto no_entry = normal_state(kFramebuffer + 4U);
  check(registry.select(no_entry).status ==
            pdispatch::CompiledSelectionStatus::NoEntry,
        "unregistered PC selected a block");

  pcpu::CpuState media(pcpu::CoreId::MediaEngine, kFramebuffer);
  media.provenance = provenance();
  check(registry.select(media).status ==
            pdispatch::CompiledSelectionStatus::ProfileMismatch,
        "wrong CPU profile did not reject");

  auto stale = normal_state();
  stale.provenance.module += "-stale";
  check(registry.select(stale).status ==
            pdispatch::CompiledSelectionStatus::ProvenanceMismatch,
        "stale module selected");
  stale = normal_state();
  stale.provenance.segment += "-stale";
  check(registry.select(stale).status ==
            pdispatch::CompiledSelectionStatus::ProvenanceMismatch,
        "stale segment selected");
  stale = normal_state();
  stale.provenance.edge += "-stale";
  check(registry.select(stale).status ==
            pdispatch::CompiledSelectionStatus::ProvenanceMismatch,
        "stale edge selected");
  stale = normal_state();
  stale.provenance.post_relocation_digest += "-stale";
  check(registry.select(stale).status ==
            pdispatch::CompiledSelectionStatus::ProvenanceMismatch,
        "stale digest selected");
  stale = normal_state();
  stale.provenance.last_executable_writer += "-stale";
  check(registry.select(stale).status ==
            pdispatch::CompiledSelectionStatus::ProvenanceMismatch,
        "stale writer selected");
  stale = normal_state();
  ++stale.provenance.instruction_visibility_epoch;
  check(registry.select(stale).status ==
            pdispatch::CompiledSelectionStatus::ProvenanceMismatch,
        "stale visibility epoch selected");

  auto wrong_delay_edge = delay_state(kFramebuffer + 8U);
  check(registry.select(wrong_delay_edge).status ==
            pdispatch::CompiledSelectionStatus::DelayFrontierMismatch,
        "unknown delay destination selected");
  auto ordinary_at_delay = normal_state(kDelay);
  check(registry.select(ordinary_at_delay).status ==
            pdispatch::CompiledSelectionStatus::DelayFrontierMismatch,
        "ordinary frontier selected a delay-only entry");
  auto malformed_owner = delay_state(kFramebuffer);
  malformed_owner.delay_slot_owner_pc -= 4U;
  check(registry.select(malformed_owner).status ==
            pdispatch::CompiledSelectionStatus::InvalidCpuState,
        "malformed delay owner was not rejected as invalid state");

  auto unknown = normal_state();
  unknown.core = static_cast<pcpu::CoreId>(0xffU);
  check(registry.select(unknown).status ==
            pdispatch::CompiledSelectionStatus::InvalidCpuState,
        "unknown core selected a block");
  auto invalid_ksu = normal_state();
  invalid_ksu.cop0.status = 1U << 3U;
  check(registry.select(invalid_ksu).status ==
            pdispatch::CompiledSelectionStatus::InvalidCpuState,
        "invalid KSU selected a block");
  auto unrunnable = normal_state();
  unrunnable.runnable = false;
  check(registry.select(unrunnable).status ==
            pdispatch::CompiledSelectionStatus::InvalidCpuState,
        "unrunnable CPU selected a block");
  auto corrupt_zero = normal_state();
  corrupt_zero.gpr[0] = 1U;
  check(registry.select(corrupt_zero).status ==
            pdispatch::CompiledSelectionStatus::InvalidCpuState,
        "corrupt architectural zero selected a block");
}

void construction_rejects_ambiguous_or_malformed_data() {
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::InvalidArtifactId,
      [](auto& specs) { specs[0].artifact_id.clear(); },
      "empty artifact ID was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::MissingCodeSpan,
      [](auto& specs) { specs[0].code_spans.clear(); },
      "artifact without code spans was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::MissingEntry,
      [](auto& specs) { specs[0].entries.clear(); },
      "artifact without entries was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::InvalidImplementationId,
      [](auto& specs) { specs[0].entries[0].implementation_id = 0U; },
      "zero implementation ID was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::DuplicateRoute,
      [](auto& specs) {
        auto alias = specs[0].entries[0];
        alias.implementation_id = 104U;
        specs[0].entries.push_back(alias);
      },
      "duplicate exact route was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::DuplicateImplementationId,
      [](auto& specs) { specs[1].entries[0].implementation_id = 101U; },
      "duplicate implementation ID was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::DuplicateArtifactId,
      [](auto& specs) { specs[1].artifact_id = specs[0].artifact_id; },
      "duplicate artifact ID was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::InvalidCore,
      [](auto& specs) {
        specs[0].core = static_cast<pcpu::CoreId>(0xfeU);
      },
      "invalid artifact core was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::InvalidCodeSpan,
      [](auto& specs) { specs[0].code_spans[0].begin += 1U; },
      "unaligned code span was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::InvalidCodeSpan,
      [](auto& specs) {
        specs[0].code_spans[0] = {0xfffffff0U, 0x00000010U};
      },
      "wrapping code span was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::OverlappingCodeSpan,
      [](auto& specs) {
        specs[0].code_spans.push_back({kFramebuffer + 4U, kFramebuffer + 8U});
      },
      "overlapping spans inside an artifact were not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::EntryOutsideArtifact,
      [](auto& specs) {
        specs[1].entries[0].pc = kStoreBurst + 16U;
        specs[1].entries[0].next_pc = kStoreBurst + 20U;
      },
      "out-of-artifact entry was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::InvalidEntryFrontier,
      [](auto& specs) { specs[0].entries[0].next_pc += 4U; },
      "malformed ordinary entry was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::InvalidEntryFrontier,
      [](auto& specs) { specs[0].entries[1].delay_slot_owner_pc -= 4U; },
      "malformed delay entry was not rejected");
  expect_build_error(
      pdispatch::RegistryBuildErrorKind::OverlappingArtifact,
      [](auto& specs) {
        auto overlap = framebuffer_artifact();
        overlap.artifact_id = "ungrouped-overlap";
        overlap.code_spans = {{kFramebuffer + 8U, kFallthrough}};
        overlap.entries = {
            {301U, kFramebuffer + 8U, kFramebuffer + 12U, 0U, false}};
        specs.push_back(std::move(overlap));
      },
      "ungrouped same-identity overlap was not rejected");
}

void grouped_aliases_versioning_and_deep_copy_are_explicit() {
  auto specs = fixture_specs();
  pdispatch::CompiledBlockRegistry copied(specs);
  specs[0].artifact_id = "mutated";
  specs[0].provenance.module = "mutated";
  specs[0].entries[0].implementation_id = 999U;
  check(copied.artifact_at(0U) != nullptr &&
            copied.artifact_at(0U)->artifact_id == "framebuffer",
        "registry did not deep-copy artifact data");
  check_found(copied, delay_state(kFramebuffer), 102U,
              "grouped overlapping delay alias was not retained");
  check_found(copied, normal_state(), 101U,
              "source mutation changed selected implementation");

  auto versioned_specs = fixture_specs();
  auto newer = framebuffer_artifact();
  newer.artifact_id = "framebuffer-v2";
  newer.provenance = provenance(8U);
  newer.entries[0].implementation_id = 401U;
  newer.entries[1].implementation_id = 402U;
  newer.entries[2].implementation_id = 403U;
  versioned_specs.push_back(std::move(newer));
  pdispatch::CompiledBlockRegistry versioned(std::move(versioned_specs));
  auto newer_state = normal_state();
  newer_state.provenance = provenance(8U);
  check_found(versioned, newer_state, 401U,
              "versioned same-address artifact did not select by provenance");
  check_found(versioned, normal_state(), 101U,
              "versioned artifact obscured the original provenance");

  auto cross_core_specs = fixture_specs();
  auto media = framebuffer_artifact();
  media.artifact_id = "framebuffer-me";
  media.core = pcpu::CoreId::MediaEngine;
  media.entries[0].implementation_id = 501U;
  media.entries[1].implementation_id = 502U;
  media.entries[2].implementation_id = 503U;
  cross_core_specs.push_back(std::move(media));
  pdispatch::CompiledBlockRegistry cross_core(std::move(cross_core_specs));
  pcpu::CpuState media_state(pcpu::CoreId::MediaEngine, kFramebuffer);
  media_state.provenance = provenance();
  check_found(cross_core, media_state, 501U,
              "different-core overlapping artifact was rejected or obscured");
}

std::vector<pdispatch::CompiledArtifactSpec> successor_specs() {
  auto source_provenance = provenance();
  source_provenance.edge = "root-edge";
  pdispatch::CompiledArtifactSpec source{
      "successor-source",
      pcpu::CoreId::Main,
      source_provenance,
      {{kSuccessorSource, kSuccessorSource + 8U}},
      {{601U, kSuccessorSource, kSuccessorSource + 4U, 0U, false}},
  };
  auto target_provenance = provenance();
  target_provenance.segment = "target-segment";
  target_provenance.edge = "child-edge";
  pdispatch::CompiledArtifactSpec target{
      "successor-target",
      pcpu::CoreId::Main,
      target_provenance,
      {{kSuccessorTarget, kSuccessorTarget + 8U}},
      {{602U, kSuccessorTarget, kSuccessorTarget + 4U, 0U, false}},
  };
  return {std::move(source), std::move(target)};
}

template <typename Mutator>
void expect_successor_error(
    const pdispatch::SuccessorBuildErrorKind expected,
    Mutator mutate, const char* message) {
  auto specs = successor_specs();
  mutate(specs);
  pdispatch::CompiledBlockRegistry registry(std::move(specs));
  try {
    pdispatch::CompiledSuccessorBindings bindings(
        registry, {{601U, 602U}});
    static_cast<void>(bindings);
  } catch (const pdispatch::SuccessorBuildError& error) {
    check(error.kind() == expected && error.source() == 601U,
          message);
    return;
  }
  throw std::runtime_error(message);
}

void successor_manifest_import_is_versioned_and_canonical() {
  const std::array<PspCompiledSuccessorEntryV1, 3U> entries{{
      {601U, 602U, 0U, 0U},
      {601U, 603U, 0U, 0U},
      {604U, 602U, 0U, 0U},
  }};
  const PspCompiledSuccessorManifestV1 manifest{
      PSPRECOMP_COMPILED_SUCCESSOR_ABI_VERSION,
      sizeof(PspCompiledSuccessorManifestV1),
      static_cast<std::uint32_t>(entries.size()),
      0U,
      entries.data(),
  };
  const auto imported =
      pdispatch::import_compiled_successor_manifest(manifest);
  check(imported.size() == entries.size() &&
            imported[0].source_implementation_id == 601U &&
            imported[0].target_implementation_id == 602U &&
            imported[1].target_implementation_id == 603U &&
            imported[2].source_implementation_id == 604U,
        "successor manifest import changed canonical bindings");
  const PspCompiledSuccessorManifestV1 empty{
      PSPRECOMP_COMPILED_SUCCESSOR_ABI_VERSION,
      sizeof(PspCompiledSuccessorManifestV1),
      0U,
      0U,
      nullptr,
  };
  check(pdispatch::import_compiled_successor_manifest(empty).empty(),
        "canonical empty successor manifest did not import");

  const auto expect_import_error =
      [](PspCompiledSuccessorManifestV1 mutated,
         const pdispatch::SuccessorManifestImportErrorKind expected,
         const char* message) {
        try {
          static_cast<void>(
              pdispatch::import_compiled_successor_manifest(mutated));
        } catch (const pdispatch::SuccessorManifestImportError& error) {
          check(error.kind() == expected, message);
          return;
        }
        throw std::runtime_error(message);
      };
  auto bad_abi = manifest;
  ++bad_abi.abi_version;
  expect_import_error(
      bad_abi,
      pdispatch::SuccessorManifestImportErrorKind::AbiMismatch,
      "successor manifest accepted a stale ABI");
  auto bad_size = manifest;
  --bad_size.struct_size;
  expect_import_error(
      bad_size,
      pdispatch::SuccessorManifestImportErrorKind::AbiMismatch,
      "successor manifest accepted a stale structure size");
  auto bad_reserved = manifest;
  bad_reserved.reserved = 1U;
  expect_import_error(
      bad_reserved,
      pdispatch::SuccessorManifestImportErrorKind::MalformedManifest,
      "successor manifest accepted a nonzero reserved field");
  auto missing_entries = manifest;
  missing_entries.bindings = nullptr;
  expect_import_error(
      missing_entries,
      pdispatch::SuccessorManifestImportErrorKind::MalformedManifest,
      "nonempty successor manifest accepted a null array");
  auto stray_empty = empty;
  stray_empty.bindings = entries.data();
  expect_import_error(
      stray_empty,
      pdispatch::SuccessorManifestImportErrorKind::MalformedManifest,
      "empty successor manifest accepted a stray array");
  auto malformed_entries = entries;
  malformed_entries[0].source_implementation_id = 0U;
  auto malformed = manifest;
  malformed.bindings = malformed_entries.data();
  expect_import_error(
      malformed,
      pdispatch::SuccessorManifestImportErrorKind::MalformedEntry,
      "successor manifest accepted implementation ID zero");
  malformed_entries = entries;
  malformed_entries[0].reserved1 = 1U;
  malformed.bindings = malformed_entries.data();
  expect_import_error(
      malformed,
      pdispatch::SuccessorManifestImportErrorKind::MalformedEntry,
      "successor manifest accepted entry reserved data");
  auto noncanonical_entries = entries;
  std::swap(noncanonical_entries[0], noncanonical_entries[1]);
  auto noncanonical = manifest;
  noncanonical.bindings = noncanonical_entries.data();
  expect_import_error(
      noncanonical,
      pdispatch::SuccessorManifestImportErrorKind::NoncanonicalBindings,
      "successor manifest accepted reordered bindings");
  noncanonical_entries = entries;
  noncanonical_entries[1] = noncanonical_entries[0];
  noncanonical.bindings = noncanonical_entries.data();
  expect_import_error(
      noncanonical,
      pdispatch::SuccessorManifestImportErrorKind::NoncanonicalBindings,
      "successor manifest accepted duplicate bindings");
}

void successor_binding_is_exact_and_provenance_only() {
  pdispatch::CompiledBlockRegistry registry(successor_specs());
  pdispatch::CompiledSuccessorBindings bindings(
      registry, {{601U, 602U}});
  check(bindings.binding_count() == 1U,
        "successor table lost its exact binding");

  pcpu::CpuState state(pcpu::CoreId::Main, kSuccessorTarget);
  state.provenance = provenance();
  state.provenance.edge = "root-edge";
  const auto before = state;
  const auto status = bindings.bind(601U, state);
  auto expected = before;
  expected.provenance = provenance();
  expected.provenance.segment = "target-segment";
  expected.provenance.edge = "child-edge";
  check(status == pdispatch::CompiledSuccessorStatus::Bound &&
            pcpu::same_cpu_state(state, expected),
        "exact successor changed state beyond target provenance");
  check_found(registry, state, 602U,
              "bound target provenance did not select its exact entry");

  auto unmatched = before;
  unmatched.pc = kSuccessorTarget + 4U;
  unmatched.next_pc = unmatched.pc + 4U;
  const auto unmatched_before = unmatched;
  check(bindings.bind(601U, unmatched) ==
                pdispatch::CompiledSuccessorStatus::NoBinding &&
            pcpu::same_cpu_state(unmatched, unmatched_before),
        "unmatched source exit mutated provenance");

  auto unknown_source = before;
  check(bindings.bind(999U, unknown_source) ==
                pdispatch::CompiledSuccessorStatus::NoBinding &&
            pcpu::same_cpu_state(unknown_source, before),
        "unknown source implementation mutated state");

  auto stale = before;
  stale.provenance.edge = "stale-root-edge";
  const auto stale_before = stale;
  check(bindings.bind(601U, stale) ==
                pdispatch::CompiledSuccessorStatus::
                    SourceProvenanceMismatch &&
            pcpu::same_cpu_state(stale, stale_before),
        "stale source provenance was rebound or mutated");

  auto invalid = before;
  invalid.gpr[0] = 1U;
  const auto invalid_before = invalid;
  check(bindings.bind(601U, invalid) ==
                pdispatch::CompiledSuccessorStatus::InvalidCpuState &&
            pcpu::same_cpu_state(invalid, invalid_before),
        "invalid CPU state was rebound or mutated");

  expect_successor_error(
      pdispatch::SuccessorBuildErrorKind::MissingSource,
      [](auto& specs) {
        specs[0].entries[0].implementation_id = 603U;
      },
      "missing successor source was not rejected");
  expect_successor_error(
      pdispatch::SuccessorBuildErrorKind::MissingTarget,
      [](auto& specs) {
        specs[1].entries[0].implementation_id = 603U;
      },
      "missing successor target was not rejected");
  expect_successor_error(
      pdispatch::SuccessorBuildErrorKind::CrossCore,
      [](auto& specs) {
        specs[1].core = pcpu::CoreId::MediaEngine;
      },
      "cross-core successor was not rejected");
  expect_successor_error(
      pdispatch::SuccessorBuildErrorKind::ArtifactMismatch,
      [](auto& specs) {
        specs[1].provenance.post_relocation_digest += "-stale";
      },
      "cross-generation successor was not rejected");

  auto ambiguous_specs = successor_specs();
  auto ambiguous_target = ambiguous_specs[1];
  ambiguous_target.artifact_id = "successor-target-ambiguous";
  ambiguous_target.provenance.edge = "other-child-edge";
  ambiguous_target.entries[0].implementation_id = 603U;
  ambiguous_specs.push_back(std::move(ambiguous_target));
  pdispatch::CompiledBlockRegistry ambiguous_registry(
      std::move(ambiguous_specs));
  try {
    pdispatch::CompiledSuccessorBindings ambiguous(
        ambiguous_registry, {{601U, 602U}, {601U, 603U}});
    static_cast<void>(ambiguous);
  } catch (const pdispatch::SuccessorBuildError& error) {
    check(error.kind() ==
              pdispatch::SuccessorBuildErrorKind::DuplicateBinding &&
              error.source() == 601U && error.target() == 603U,
          "ambiguous successor reported the wrong rejection");
    return;
  }
  throw std::runtime_error(
      "ambiguous source exit frontier was not rejected");
}

}  // namespace

int main() {
  try {
    exact_routes_and_canonicalization();
    selection_rejects_identity_and_frontier_drift();
    construction_rejects_ambiguous_or_malformed_data();
    grouped_aliases_versioning_and_deep_copy_are_explicit();
    successor_manifest_import_is_versioned_and_canonical();
    successor_binding_is_exact_and_provenance_only();
  } catch (const std::exception& error) {
    std::cerr << "compiled registry test failed: " << error.what() << '\n';
    return EXIT_FAILURE;
  }
  std::cout << "compiled registry test passed\n";
  return EXIT_SUCCESS;
}
