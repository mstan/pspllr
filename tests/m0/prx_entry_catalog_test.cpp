#include "prx_entry_catalog.hpp"
#include "prx_image_identity.hpp"
#include "rooted_block_planner.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace pb = psprecomp::baremetal;
namespace pd = psprecomp::recompiler::discovery;
namespace pr = psprecomp::recompiler;

constexpr std::uint32_t kRx =
    pb::kElfProgramFlagReadable | pb::kElfProgramFlagExecutable;
constexpr std::uint32_t kRw =
    pb::kElfProgramFlagReadable | pb::kElfProgramFlagWritable;

class CatalogMemoryOwner final : public pb::LoadedPrxMemory {
 public:
  std::uint32_t read_u32(std::uint32_t) override { return 0U; }
  void write_u32(std::uint32_t, std::uint32_t) override {}
};

class FailingMemoryOwner final : public pb::LoadedPrxMemory {
 public:
  std::uint32_t read_u32(std::uint32_t) override {
    throw std::runtime_error("synthetic read failure");
  }
  void write_u32(std::uint32_t, std::uint32_t) override {}
};

class CountingMemoryOwner final : public pb::LoadedPrxMemory {
 public:
  CountingMemoryOwner(const std::uint32_t base,
                      std::vector<std::uint32_t> words)
      : base_(base), words_(std::move(words)) {}

  std::uint32_t read_u32(const std::uint32_t address) override {
    ++read_count;
    if (read_count > words_.size() || address < base_ ||
        ((address - base_) & 3U) != 0U) {
      throw std::runtime_error("read beyond rooted block");
    }
    return words_[(address - base_) / 4U];
  }
  void write_u32(std::uint32_t, std::uint32_t) override {}

  std::size_t read_count{};

 private:
  std::uint32_t base_{};
  std::vector<std::uint32_t> words_;
};

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

pb::LoadedSegment segment(const std::uint32_t address,
                          const std::uint32_t memory_size,
                          const std::uint32_t file_size,
                          const std::uint32_t flags,
                          const std::size_t program_header_index) {
  pb::LoadedSegment result;
  result.runtime_address = address;
  result.bytes.resize(memory_size, 0U);
  result.file_size = file_size;
  result.flags = flags;
  result.program_header_index = program_header_index;
  return result;
}

pb::LoadedPrx representative_image(const std::uint32_t base) {
  pb::LoadedPrx loaded;
  loaded.entry = base;
  loaded.segments.push_back(segment(base, 0x40U, 0x20U, kRx, 2U));
  loaded.segments.push_back(
      segment(base + 0x1000U, 0x40U, 0x40U, kRw, 4U));
  pb::ModuleInfo module;
  module.name = "CatalogModule";
  loaded.module_info = std::move(module);

  pb::ExportLibrary library_b;
  library_b.name = "LibraryB";
  library_b.version = 0x0102U;
  library_b.attributes = 0x0304U;
  library_b.function_nids = {2U, 1U};
  library_b.function_addresses = {base + 8U, base + 4U};

  pb::ExportLibrary library_a;
  library_a.name = "LibraryA";
  library_a.version = 0x0506U;
  library_a.attributes = 0x0708U;
  library_a.function_nids = {3U, 3U};
  library_a.function_addresses = {base + 8U, base + 8U};

  pb::ExportLibrary anonymous;
  anonymous.function_nids = {4U};
  anonymous.function_addresses = {base};
  loaded.exports = {
      std::move(library_b), std::move(library_a), std::move(anonymous)};
  return loaded;
}

pr::CBlockIdentity identity(const std::string& stem) {
  return {stem, "", "", "", "", "PrxImage", 1U};
}

pr::CBlockIdentity emitter_identity(const std::string& stem) {
  return {stem, "direct-module", "direct-segment", "direct-edge",
          "sha256:synthetic", "PrxImage", 1U};
}

void put_word(pb::LoadedSegment& target, const std::size_t index,
              const std::uint32_t word) {
  const auto at = index * 4U;
  target.bytes[at] = static_cast<std::uint8_t>(word);
  target.bytes[at + 1U] = static_cast<std::uint8_t>(word >> 8U);
  target.bytes[at + 2U] = static_cast<std::uint8_t>(word >> 16U);
  target.bytes[at + 3U] = static_cast<std::uint8_t>(word >> 24U);
}

std::uint32_t jump_word(const std::uint32_t opcode,
                        const std::uint32_t target) {
  return (opcode << 26U) | ((target >> 2U) & 0x03ffffffU);
}

std::uint32_t branch_word(const std::uint32_t opcode,
                          const std::uint8_t rs, const std::uint8_t rt,
                          const std::int16_t displacement) {
  return (opcode << 26U) | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(displacement);
}

std::uint32_t jr_word(const std::uint8_t rs) {
  return (static_cast<std::uint32_t>(rs) << 21U) | 0x08U;
}

std::uint32_t jalr_word(const std::uint8_t rs, const std::uint8_t rd) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x09U;
}

void expect_rejection(const pb::LoadedPrx& loaded,
                      const pd::PrxEntryCatalogStatus status,
                      const std::string& diagnostic,
                      const pd::PrxEntryCore core = pd::PrxEntryCore::Main,
                      const pd::PrxEntryProfile profile =
                          pd::PrxEntryProfile::Main) {
  const auto result = pd::catalog_prx_entries(loaded, core, profile);
  check(!result.succeeded(), "invalid PRX entry catalog unexpectedly passed");
  check(result.status == status,
        "invalid PRX entry catalog returned the wrong status");
  check(result.entries.empty(),
        "invalid PRX entry catalog exposed partial evidence");
  check(result.diagnostic.find(diagnostic) != std::string::npos,
        "PRX entry catalog rejection lost its stable reason");
}

void exact_order_merge_and_copy() {
  constexpr std::uint32_t kBase = 0x08810000U;
  auto loaded = representative_image(kBase);
  const auto catalog = pd::catalog_prx_entries(
      loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(catalog.succeeded(), catalog.diagnostic);
  check(catalog.entries.size() == 3U &&
            catalog.entries[0].pc == kBase &&
            catalog.entries[1].pc == kBase + 4U &&
            catalog.entries[2].pc == kBase + 8U,
        "catalog PCs were not sorted deterministically");

  const auto& merged_entry = catalog.entries[0];
  check(merged_entry.core == pd::PrxEntryCore::Main &&
            merged_entry.profile == pd::PrxEntryProfile::Main &&
            merged_entry.segment.runtime_address == kBase &&
            merged_entry.segment.memory_size == 0x40U &&
            merged_entry.segment.file_size == 0x20U &&
            merged_entry.segment.flags == kRx &&
            merged_entry.segment.program_header_index ==
                std::optional<std::size_t>(2U) &&
            merged_entry.origins.size() == 2U &&
            merged_entry.origins[0].source ==
                pd::PrxEntrySource::ModuleEntry &&
            merged_entry.origins[0].module_name == "CatalogModule" &&
            !merged_entry.origins[0].library_name.has_value() &&
            !merged_entry.origins[0].nid.has_value() &&
            merged_entry.origins[1].source ==
                pd::PrxEntrySource::ExportFunction &&
            !merged_entry.origins[1].library_name.has_value() &&
            merged_entry.origins[1].nid == std::optional<std::uint32_t>(4U),
        "same-PC module/export evidence was not merged in source order");

  const auto& duplicate_entry = catalog.entries[2];
  check(duplicate_entry.origins.size() == 2U &&
            duplicate_entry.origins[0].library_name ==
                std::optional<std::string>("LibraryA") &&
            duplicate_entry.origins[0].nid ==
                std::optional<std::uint32_t>(3U) &&
            duplicate_entry.origins[0].library_version == 0x0506U &&
            duplicate_entry.origins[0].library_attributes == 0x0708U &&
            duplicate_entry.origins[1].library_name ==
                std::optional<std::string>("LibraryB") &&
            duplicate_entry.origins[1].nid ==
                std::optional<std::uint32_t>(2U),
        "same-PC export origins were not sorted or exact duplicates merged");

  loaded.module_info->name = "MutatedModule";
  loaded.exports[1].name = "MutatedLibrary";
  loaded.exports[1].function_nids[0] = 99U;
  loaded.segments[0].flags = kRw;
  check(catalog.entries[0].origins[0].module_name == "CatalogModule" &&
            catalog.entries[2].origins[0].library_name ==
                std::optional<std::string>("LibraryA") &&
            catalog.entries[2].origins[0].nid ==
                std::optional<std::uint32_t>(3U) &&
            catalog.entries[0].segment.flags == kRx,
        "catalog retained aliases into mutable LoadedPrx evidence");
}

void sentinel_and_relocation_bases() {
  for (const auto base : {0x08810000U, 0x88020000U}) {
    auto loaded = representative_image(base);
    loaded.entry = UINT32_MAX;
    const auto catalog = pd::catalog_prx_entries(
        loaded, pd::PrxEntryCore::MediaEngine,
        pd::PrxEntryProfile::MediaEngine);
    check(catalog.succeeded() && catalog.entries.size() == 3U &&
              catalog.entries[0].pc == base &&
              catalog.entries[0].origins.size() == 1U &&
              catalog.entries[0].origins[0].source ==
                  pd::PrxEntrySource::ExportFunction &&
              catalog.entries[0].core == pd::PrxEntryCore::MediaEngine &&
              catalog.entries[0].profile ==
                  pd::PrxEntryProfile::MediaEngine,
          "module-entry sentinel or relocated base changed export evidence");
  }

  pb::LoadedPrx empty;
  empty.entry = UINT32_MAX;
  empty.segments.push_back(segment(0x1000U, 4U, 4U, kRx, 0U));
  const auto catalog = pd::catalog_prx_entries(
      empty, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(catalog.succeeded() && catalog.entries.empty(),
        "module-entry sentinel did not produce an empty evidence catalog");

  auto exported_sentinel = representative_image(0x08810000U);
  exported_sentinel.entry = UINT32_MAX;
  exported_sentinel.exports[0].function_addresses[0] = UINT32_MAX;
  expect_rejection(exported_sentinel, pd::PrxEntryCatalogStatus::InvalidImage,
                   "not four-byte aligned");
}

void attached_segments_retain_entry_evidence() {
  constexpr std::uint32_t kBase = 0x08810000U;
  auto loaded = representative_image(kBase);
  loaded.memory = std::make_shared<CatalogMemoryOwner>();
  for (auto& loaded_segment : loaded.segments) {
    loaded_segment.attached_size =
        static_cast<std::uint32_t>(loaded_segment.bytes.size());
    loaded_segment.bytes.clear();
    loaded_segment.bytes.shrink_to_fit();
  }

  const auto catalog = pd::catalog_prx_entries(
      loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(catalog.succeeded() && catalog.entries.size() == 3U &&
            catalog.entries[0].segment.memory_size == 0x40U &&
            catalog.entries[0].segment.file_size == 0x20U &&
            catalog.entries[0].segment.flags == kRx &&
            catalog.entries[0].segment.program_header_index ==
                std::optional<std::size_t>(2U),
        "attached segments lost durable PT_LOAD entry evidence");
}

void real_cpu_branch_module_entry_is_cataloged() {
  constexpr std::uint32_t kLoadBase = 0x08804000U;
  constexpr std::uint32_t kExpectedEntry = 0x088040acU;
  const auto loaded = pb::PrxImage::from_file(PSP_CPU_BRANCH_PRX).load(kLoadBase);
  const auto catalog = pd::catalog_prx_entries(
      loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(catalog.succeeded(), catalog.diagnostic);
  const auto found = std::find_if(
      catalog.entries.begin(), catalog.entries.end(),
      [](const pd::PrxEntry& entry) { return entry.pc == kExpectedEntry; });
  check(found != catalog.entries.end() &&
            std::any_of(
                found->origins.begin(), found->origins.end(),
                [](const pd::PrxEntryOrigin& origin) {
                  return origin.source == pd::PrxEntrySource::ModuleEntry;
                }) &&
            (found->segment.flags & pb::kElfProgramFlagExecutable) != 0U,
        "real cpu_branch module entry lost executable authoritative evidence");
}

void relocated_image_identity_is_canonical() {
  constexpr std::uint32_t kBase = 0x08810000U;
  auto image = representative_image(kBase);
  const auto baseline = pb::relocated_prx_image_identity(image);
  check(baseline.succeeded() &&
            baseline.digest.rfind("sha256:relocated-image-v1:", 0U) == 0U &&
            baseline.digest.size() == 90U,
        "synthetic relocated image identity was not canonical");

  auto permuted = image;
  std::reverse(permuted.segments.begin(), permuted.segments.end());
  check(pb::relocated_prx_image_identity(permuted).digest == baseline.digest,
        "relocated image identity depends on input segment order");

  auto changed_byte = image;
  changed_byte.segments[0].bytes[0] ^= 1U;
  check(pb::relocated_prx_image_identity(changed_byte).digest !=
            baseline.digest,
        "relocated image identity ignored a byte change");
  auto changed_address = image;
  changed_address.segments[1].runtime_address += 4U;
  check(pb::relocated_prx_image_identity(changed_address).digest !=
            baseline.digest,
        "relocated image identity ignored an address change");
  auto changed_bss = image;
  changed_bss.segments[0].bytes.back() = 1U;
  check(pb::relocated_prx_image_identity(changed_bss).digest !=
            baseline.digest,
        "relocated image identity ignored BSS bytes");
  auto changed_size = image;
  changed_size.segments[0].bytes.push_back(0U);
  check(pb::relocated_prx_image_identity(changed_size).digest !=
            baseline.digest,
        "relocated image identity ignored a trailing size change");

  auto duplicate = image;
  duplicate.segments[1].runtime_address =
      duplicate.segments[0].runtime_address;
  check(!pb::relocated_prx_image_identity(duplicate).succeeded(),
        "duplicate relocated segment base was admitted");
  pb::LoadedPrx empty;
  check(!pb::relocated_prx_image_identity(empty).succeeded(),
        "segmentless relocated image was admitted");
  auto overlapping = image;
  overlapping.segments[1].runtime_address =
      overlapping.segments[0].runtime_address + 4U;
  check(!pb::relocated_prx_image_identity(overlapping).succeeded(),
        "overlapping relocated segments were admitted");
  pb::LoadedPrx zero_length;
  zero_length.segments.emplace_back(0x00001000U,
                                    std::vector<std::uint8_t>{});
  const auto zero_length_identity =
      pb::relocated_prx_image_identity(zero_length);
  check(zero_length_identity.succeeded() &&
            zero_length_identity.digest.rfind(
                "sha256:relocated-image-v1:", 0U) == 0U,
        "zero-length relocated segment behavior was not deterministic");
  pb::LoadedPrx wrapping;
  wrapping.segments.push_back(
      segment(0xfffffffcU, 8U, 8U, kRx, 0U));
  check(!pb::relocated_prx_image_identity(wrapping).succeeded(),
        "wrapping relocated segment was admitted");

  auto counted_owner =
      std::make_shared<CountingMemoryOwner>(kBase,
                                             std::vector<std::uint32_t>{});
  auto attached = image;
  attached.memory = counted_owner;
  for (auto& attached_segment : attached.segments) {
    attached_segment.attached_size =
        static_cast<std::uint32_t>(attached_segment.bytes.size());
    attached_segment.bytes.clear();
  }
  check(!pb::relocated_prx_image_identity(attached).succeeded() &&
            counted_owner->read_count == 0U,
        "relocated identity read an attached memory owner");

  const auto cpu_branch = pb::relocated_prx_image_identity(
      pb::PrxImage::from_file(PSP_CPU_BRANCH_PRX).load(0x08804000U));
  check(cpu_branch.succeeded() &&
            cpu_branch.digest ==
                "sha256:relocated-image-v1:"
                "2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35",
        "shared identity changed the locked cpu_branch relocated digest");
}

void canonical_root_identity_is_reversible() {
  constexpr std::uint32_t kBase = 0x08810000U;
  const auto loaded = representative_image(kBase);
  const auto catalog = pd::catalog_prx_entries(
      loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(catalog.succeeded() && !catalog.entries.empty(),
        "representative root catalog was unavailable");
  const auto canonical =
      pd::canonical_prx_root_identity(catalog.entries.front());
  constexpr const char* kEncodedModule =
      "0000000d:436174616c6f674d6f64756c65";
  const std::string expected_edge =
      std::string{"prx-root-v1:core=00;profile=00;pc=08810000;"
                  "count=00000002;o=src=00,mod="} +
      kEncodedModule +
      ",lib=n,nid=n,ver=0000,attr=0000;o=src=01,mod=" +
      kEncodedModule +
      ",lib=n,nid=y00000004,ver=0000,attr=0000";
  check(canonical.succeeded() &&
            canonical.identity.module ==
                std::string{"prx-module-v1:name="} + kEncodedModule &&
            canonical.identity.segment ==
                "prx-ptload-v1:ph=0000000000000002;va=08810000;"
                "ms=00000040;fs=00000020;fl=00000005" &&
            canonical.identity.edge == expected_edge,
        "canonical root identity did not retain exact catalog evidence");

  auto permuted = catalog.entries.front();
  std::reverse(permuted.origins.begin(), permuted.origins.end());
  permuted.origins.push_back(permuted.origins.front());
  check(pd::canonical_prx_root_identity(permuted).identity.edge ==
            canonical.identity.edge,
        "canonical root identity depends on origin order or duplicates");

  const auto expect_segment_change =
      [&canonical](pd::PrxEntry changed, const std::string& field) {
        const auto encoded =
            pd::canonical_prx_root_identity(changed);
        check(encoded.succeeded() &&
                  encoded.identity.segment !=
                      canonical.identity.segment,
              "canonical segment identity ignored " + field);
      };
  auto changed_segment = catalog.entries.front();
  changed_segment.segment.runtime_address -= 4U;
  expect_segment_change(changed_segment, "runtime address");
  changed_segment = catalog.entries.front();
  ++changed_segment.segment.memory_size;
  expect_segment_change(changed_segment, "memory size");
  changed_segment = catalog.entries.front();
  ++changed_segment.segment.file_size;
  expect_segment_change(changed_segment, "file size");
  changed_segment = catalog.entries.front();
  changed_segment.segment.flags |= pb::kElfProgramFlagWritable;
  expect_segment_change(changed_segment, "flags");
  changed_segment = catalog.entries.front();
  ++*changed_segment.segment.program_header_index;
  expect_segment_change(changed_segment, "program-header index");

  auto changed_edge = catalog.entries.front();
  changed_edge.pc += 4U;
  check(pd::canonical_prx_root_identity(changed_edge).identity.edge !=
            canonical.identity.edge,
        "canonical root edge ignored the root PC");
  changed_edge = catalog.entries.front();
  changed_edge.core = pd::PrxEntryCore::MediaEngine;
  changed_edge.profile = pd::PrxEntryProfile::MediaEngine;
  check(pd::canonical_prx_root_identity(changed_edge).identity.edge !=
            canonical.identity.edge,
        "canonical root edge ignored core/profile identity");
  changed_edge = catalog.entries.front();
  ++*changed_edge.origins.back().nid;
  ++changed_edge.origins.back().library_version;
  ++changed_edge.origins.back().library_attributes;
  changed_edge.origins.back().library_name = "named";
  check(pd::canonical_prx_root_identity(changed_edge).identity.edge !=
            canonical.identity.edge,
        "canonical root edge ignored export-origin fields");

  auto arbitrary_bytes = catalog.entries.front();
  arbitrary_bytes.origins.clear();
  pd::PrxEntryOrigin absent_library;
  absent_library.source = pd::PrxEntrySource::ExportFunction;
  absent_library.module_name =
      std::string{"A\0;\xff", 4U};
  absent_library.nid = 7U;
  auto empty_library = absent_library;
  empty_library.library_name = std::string{};
  arbitrary_bytes.origins = {empty_library, absent_library};
  const auto arbitrary =
      pd::canonical_prx_root_identity(arbitrary_bytes);
  check(arbitrary.succeeded() &&
            arbitrary.identity.module ==
                "prx-module-v1:name=00000004:41003bff" &&
            arbitrary.identity.edge.find(
                "mod=00000004:41003bff,lib=n,nid=y00000007") !=
                std::string::npos &&
            arbitrary.identity.edge.find(
                "mod=00000004:41003bff,lib=s00000000:,"
                "nid=y00000007") != std::string::npos,
        "root identity did not reversibly encode arbitrary or optional bytes");

  auto malformed = catalog.entries.front();
  malformed.segment.program_header_index.reset();
  check(!pd::canonical_prx_root_identity(malformed).succeeded(),
        "root identity admitted missing program-header evidence");
  malformed = catalog.entries.front();
  malformed.origins[0].module_name = "different-module";
  check(!pd::canonical_prx_root_identity(malformed).succeeded(),
        "root identity admitted disagreeing merged module evidence");
  malformed = catalog.entries.front();
  malformed.origins[0].nid = 1U;
  check(!pd::canonical_prx_root_identity(malformed).succeeded(),
        "root identity admitted malformed module-entry evidence");
  malformed = catalog.entries.front();
  malformed.origins.back().nid.reset();
  check(!pd::canonical_prx_root_identity(malformed).succeeded(),
        "root identity admitted an export without a NID");
  malformed = catalog.entries.front();
  malformed.origins[0].source =
      static_cast<pd::PrxEntrySource>(0xffU);
  check(!pd::canonical_prx_root_identity(malformed).succeeded(),
        "root identity admitted an invalid origin source");
  malformed = catalog.entries.front();
  malformed.profile = pd::PrxEntryProfile::MediaEngine;
  check(!pd::canonical_prx_root_identity(malformed).succeeded(),
        "root identity admitted a mismatched core/profile");
}

void rooted_block_planning() {
  constexpr std::uint32_t kBase = 0x08810000U;
  constexpr std::uint32_t kWords[] = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0xafc40000U, 0xafc50004U, 0x0e204010U, 0x00000000U};
  auto loaded = representative_image(kBase);
  for (std::size_t index = 0U; index < std::size(kWords); ++index) {
    put_word(loaded.segments[0], index, kWords[index]);
  }
  const auto catalog = pd::catalog_prx_entries(
      loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  const auto planned = pd::plan_rooted_main_block(
      loaded, catalog, kBase, identity("synthetic_root"));
  const auto canonical =
      pd::canonical_prx_root_identity(catalog.entries.front());
  check(planned.succeeded() &&
            planned.request.words ==
                std::vector<std::uint32_t>(std::begin(kWords),
                                           std::end(kWords)) &&
            planned.request.identity.module ==
                canonical.identity.module &&
            planned.request.identity.segment ==
                canonical.identity.segment &&
            planned.request.identity.edge ==
                canonical.identity.edge &&
            !planned.request.identity.post_relocation_digest.empty(),
        "synthetic rooted planner did not select the exact terminal block");
  auto exact_identity = identity("synthetic_exact_digest");
  exact_identity.module = planned.request.identity.module;
  exact_identity.segment = planned.request.identity.segment;
  exact_identity.edge = planned.request.identity.edge;
  exact_identity.post_relocation_digest =
      planned.request.identity.post_relocation_digest;
  check(pd::plan_rooted_main_block(loaded, catalog, kBase,
                                   exact_identity)
            .succeeded(),
        "exact relocated-image digest was not admitted");
  auto external_identity = identity("external_attestation");
  external_identity.last_executable_writer = "external-writer";
  external_identity.instruction_visibility_epoch = 99U;
  const auto externally_attested = pd::plan_rooted_main_block(
      loaded, catalog, kBase, std::move(external_identity));
  check(externally_attested.succeeded() &&
            externally_attested.request.identity.symbol_stem ==
                "external_attestation" &&
            externally_attested.request.identity.last_executable_writer ==
                "external-writer" &&
            externally_attested.request.identity
                    .instruction_visibility_epoch == 99U,
        "rooted planning fabricated or rewrote external identity authority");
  for (const auto* field : {"module", "segment", "edge"}) {
    auto stale_root_identity = exact_identity;
    stale_root_identity.symbol_stem =
        std::string{"stale_"} + field;
    if (std::string{field} == "module") {
      stale_root_identity.module += "-stale";
    } else if (std::string{field} == "segment") {
      stale_root_identity.segment += "-stale";
    } else {
      stale_root_identity.edge += "-stale";
    }
    const auto rejected = pd::plan_rooted_main_block(
        loaded, catalog, kBase, std::move(stale_root_identity));
    check(rejected.status == pd::RootedBlockPlanStatus::InvalidRequest &&
              rejected.request.words.empty() &&
              !rejected.terminal.has_value() &&
              rejected.queue_candidates.empty() &&
              rejected.unresolved_edges.empty(),
          std::string{"stale rooted "} + field +
              " identity exposed partial authority");
  }
  auto stale_identity = identity("synthetic_stale_digest");
  stale_identity.post_relocation_digest =
      "sha256:relocated-image-v1:"
      "0000000000000000000000000000000000000000000000000000000000000000";
  const auto stale = pd::plan_rooted_main_block(
      loaded, catalog, kBase, std::move(stale_identity));
  check(stale.status == pd::RootedBlockPlanStatus::InvalidRequest &&
            stale.request.words.empty(),
        "stale caller digest exposed a rooted request");
  auto mutated_elsewhere = loaded;
  mutated_elsewhere.segments[1].bytes[0] ^= 1U;
  const auto mutated_catalog = pd::catalog_prx_entries(
      mutated_elsewhere, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  auto formerly_exact = identity("mutated_elsewhere");
  formerly_exact.post_relocation_digest =
      planned.request.identity.post_relocation_digest;
  const auto mutation_rejection = pd::plan_rooted_main_block(
      mutated_elsewhere, mutated_catalog, kBase, std::move(formerly_exact));
  check(mutation_rejection.status ==
                pd::RootedBlockPlanStatus::InvalidRequest &&
            mutation_rejection.request.words.empty(),
        "mutation outside the selected block retained whole-image identity");
  const auto planned_emission = pr::emit_main_block_c(planned.request);
  pr::CMainBlockRequest direct{
      std::vector<std::uint32_t>(std::begin(kWords), std::end(kWords)),
      kBase, planned.request.identity, false, 0U};
  const auto direct_emission = pr::emit_main_block_c(direct);
  check(planned_emission.succeeded() && direct_emission.succeeded() &&
            planned_emission.source == direct_emission.source,
        "planned request emission differs from the exact direct request");

  pr::CMainBlockRequest prefix_bound{
      std::vector<std::uint32_t>(126U, 0x24420001U), kBase,
      emitter_identity("prefix_bound"), false, 0U};
  check(pr::plan_main_block_prefix(prefix_bound).needs_more_words,
        "rooted prefix planner closed with terminal-plus-delay capacity");
  prefix_bound.words.push_back(0x24420001U);
  const auto exhausted_prefix = pr::plan_main_block_prefix(prefix_bound);
  check(!exhausted_prefix.succeeded() &&
            !exhausted_prefix.needs_more_words,
        "127 linear words requested an impossible terminal plus delay");
  prefix_bound.words.back() = 0x0e204010U;
  check(pr::plan_main_block_prefix(prefix_bound).needs_more_words,
        "127-word prefix ending in a terminal did not request its delay");

  pr::CMainBlockRequest near_wrap{
      {0x24420001U}, 0xfffffff8U, emitter_identity("near_wrap"), false, 0U};
  check(!pr::plan_main_block_prefix(near_wrap).needs_more_words,
        "near-wrap linear prefix requested an impossible transfer pair");
  near_wrap.words.front() = 0x0bffffffU;
  check(!pr::plan_main_block_prefix(near_wrap).needs_more_words,
        "near-wrap terminal requested an impossible delay word");

  const auto no_authority = pd::plan_rooted_main_block(
      loaded, catalog, kBase + 12U, identity("no_authority"));
  check(no_authority.status == pd::RootedBlockPlanStatus::InvalidAuthority,
        "uncataloged PC gained rooted planning authority");
  auto invalid_identity = identity("valid_stem");
  invalid_identity.symbol_stem = "Invalid-Stem";
  check(pd::plan_rooted_main_block(loaded, catalog, kBase,
                                   std::move(invalid_identity))
                .status == pd::RootedBlockPlanStatus::InvalidRequest,
        "invalid rooted caller identity was misclassified as guest code");
  auto missing_writer = identity("missing_writer");
  missing_writer.last_executable_writer.clear();
  check(pd::plan_rooted_main_block(loaded, catalog, kBase,
                                   std::move(missing_writer))
                .status == pd::RootedBlockPlanStatus::InvalidRequest,
        "rooted planner admitted an unattested executable writer");
  auto zero_epoch = identity("zero_epoch");
  zero_epoch.instruction_visibility_epoch = 0U;
  check(pd::plan_rooted_main_block(loaded, catalog, kBase,
                                   std::move(zero_epoch))
                .status == pd::RootedBlockPlanStatus::InvalidRequest,
        "rooted planner admitted a zero visibility epoch");
  auto changed_module = loaded;
  changed_module.module_info->name = "ChangedCatalogModule";
  const auto changed_module_catalog = pd::catalog_prx_entries(
      changed_module, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  auto old_root_identity = planned.request.identity;
  old_root_identity.symbol_stem = "stale_module_evidence";
  check(pd::plan_rooted_main_block(
            changed_module, changed_module_catalog, kBase,
            std::move(old_root_identity))
                .status == pd::RootedBlockPlanStatus::InvalidRequest,
        "mutated module evidence retained the old canonical root identity");
  auto fabricated = catalog;
  auto invented = fabricated.entries.front();
  invented.pc = kBase + 12U;
  fabricated.entries.push_back(std::move(invented));
  check(pd::plan_rooted_main_block(loaded, fabricated, kBase + 12U,
                                   identity("fabricated"))
                .status == pd::RootedBlockPlanStatus::InvalidAuthority,
        "fabricated public catalog gained rooted authority");
  auto other_image = loaded;
  other_image.exports.clear();
  check(pd::plan_rooted_main_block(other_image, catalog, kBase,
                                   identity("stale_root_metadata"))
                .status == pd::RootedBlockPlanStatus::InvalidAuthority,
        "catalog with stale root metadata gained rooted authority");

  auto missing = loaded;
  for (std::size_t index = 0U; index < 8U; ++index) {
    put_word(missing.segments[0], index, 0x24420001U);
  }
  auto missing_catalog = pd::catalog_prx_entries(
      missing, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(pd::plan_rooted_main_block(missing, missing_catalog, kBase,
                                   identity("missing_terminal"))
                .status == pd::RootedBlockPlanStatus::InvalidBlock,
        "linear file bound invented a rooted block end");

  auto unsupported = loaded;
  put_word(unsupported.segments[0], 0U, 0x34420001U);
  auto unsupported_catalog = pd::catalog_prx_entries(
      unsupported, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(pd::plan_rooted_main_block(unsupported, unsupported_catalog, kBase,
                                   identity("unsupported"))
                .status == pd::RootedBlockPlanStatus::InvalidBlock,
        "unsupported rooted instruction was admitted");

  auto unsafe = loaded;
  put_word(unsafe.segments[0], 0U, 0x0e204010U);
  put_word(unsafe.segments[0], 1U, 0x8c020000U);
  auto unsafe_catalog = pd::catalog_prx_entries(
      unsafe, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(pd::plan_rooted_main_block(unsafe, unsafe_catalog, kBase,
                                   identity("unsafe_delay"))
                .status == pd::RootedBlockPlanStatus::InvalidBlock,
        "unsafe rooted delay was admitted");

  auto bounded = loaded;
  bounded.entry = kBase + 28U;
  bounded.exports.clear();
  put_word(bounded.segments[0], 7U, 0x0e204010U);
  auto bounded_catalog = pd::catalog_prx_entries(
      bounded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(pd::plan_rooted_main_block(bounded, bounded_catalog, kBase + 28U,
                                   identity("bounded"))
                .status == pd::RootedBlockPlanStatus::InvalidBlock,
        "terminal at file bound invented a delay word");

  auto attached = loaded;
  attached.memory = std::make_shared<FailingMemoryOwner>();
  for (auto& attached_segment : attached.segments) {
    attached_segment.attached_size =
        static_cast<std::uint32_t>(attached_segment.bytes.size());
    attached_segment.bytes.clear();
  }
  auto attached_catalog = pd::catalog_prx_entries(
      attached, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(pd::plan_rooted_main_block(attached, attached_catalog, kBase,
                                   identity("read_failure"))
                .status == pd::RootedBlockPlanStatus::InvalidAuthority,
        "attached image was read through a potentially stateful owner");

  auto counted = loaded;
  auto counting_owner = std::make_shared<CountingMemoryOwner>(
      kBase, std::vector<std::uint32_t>(std::begin(kWords),
                                        std::end(kWords)));
  counted.memory = counting_owner;
  for (auto& attached_segment : counted.segments) {
    attached_segment.attached_size =
        static_cast<std::uint32_t>(attached_segment.bytes.size());
    attached_segment.bytes.clear();
  }
  auto counted_catalog = pd::catalog_prx_entries(
      counted, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(pd::plan_rooted_main_block(counted, counted_catalog, kBase,
                                   identity("counted_reads"))
                .status == pd::RootedBlockPlanStatus::InvalidAuthority &&
            counting_owner->read_count == 0U,
        "rooted planner perturbed an attached memory owner");
}

void rooted_frontier_classification() {
  constexpr std::uint32_t kBase = 0x08810000U;
  const auto plan_words = [](const std::uint32_t base,
                             const std::vector<std::uint32_t>& words,
                             const std::string& stem) {
    auto loaded = representative_image(base);
    for (std::size_t index = 0U; index < words.size(); ++index) {
      put_word(loaded.segments[0], index, words[index]);
    }
    const auto catalog = pd::catalog_prx_entries(
        loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
    return pd::plan_rooted_main_block(
        loaded, catalog, base, identity(stem));
  };

  const auto jump = plan_words(
      kBase, {jump_word(2U, kBase + 0x10U), 0U}, "frontier_jump");
  check(jump.succeeded() && jump.terminal.has_value() &&
            jump.terminal->kind == pr::CMainTerminalKind::Jump &&
            jump.terminal->terminal_pc == kBase &&
            jump.terminal->delay_pc == kBase + 4U &&
            jump.terminal->direct_target_pc ==
                std::optional<std::uint32_t>(kBase + 0x10U) &&
            jump.queue_candidates.size() == 1U &&
            jump.queue_candidates[0].pc == kBase + 0x10U &&
            jump.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::JumpTarget} &&
            jump.unresolved_edges.empty(),
        "direct J frontier evidence was not exact");
  const auto jump_to_delay = plan_words(
      kBase, {jump_word(2U, kBase + 4U), 0U}, "frontier_jump_to_delay");
  check(jump_to_delay.succeeded() &&
            jump_to_delay.queue_candidates.size() == 1U &&
            jump_to_delay.queue_candidates[0].pc == kBase + 4U,
        "explicit J target equal to the executed delay PC was suppressed");

  const auto call = plan_words(
      kBase, {jump_word(3U, kBase + 0x10U), 0U}, "frontier_call");
  check(call.succeeded() && call.terminal.has_value() &&
            call.terminal->kind == pr::CMainTerminalKind::Call &&
            call.terminal->link_register ==
                std::optional<std::uint8_t>(31U) &&
            call.terminal->link_continuation_pc ==
                std::optional<std::uint32_t>(kBase + 8U) &&
            call.queue_candidates.size() == 2U &&
            call.queue_candidates[0].pc == kBase + 8U &&
            call.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::CallContinuation} &&
            call.queue_candidates[1].pc == kBase + 0x10U &&
            call.queue_candidates[1].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::CallTarget} &&
            call.unresolved_edges.empty(),
        "direct JAL target/link/continuation frontier was not exact");
  for (const auto& candidate : call.queue_candidates) {
    check(candidate.source_terminal_pc == kBase &&
              candidate.parent_edge_provenance ==
                  call.request.identity.edge &&
              candidate.post_relocation_digest ==
                  call.request.identity.post_relocation_digest &&
              candidate.last_executable_writer ==
                  call.request.identity.last_executable_writer &&
              candidate.instruction_visibility_epoch ==
                  call.request.identity.instruction_visibility_epoch,
          "queue candidate lost immutable parent image provenance");
  }
  const auto merged_call = plan_words(
      kBase, {jump_word(3U, kBase + 8U), 0U}, "frontier_call_merge");
  check(merged_call.succeeded() &&
            merged_call.queue_candidates.size() == 1U &&
            merged_call.queue_candidates[0].pc == kBase + 8U &&
            merged_call.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::CallTarget,
                    pd::RootedEdgeKind::CallContinuation},
        "equal JAL target and continuation were not merged");

  const auto merged_branch = plan_words(
      kBase, {branch_word(4U, 2U, 3U, 1), 0U}, "frontier_beq_merge");
  check(merged_branch.succeeded() && merged_branch.terminal.has_value() &&
            merged_branch.terminal->kind ==
                pr::CMainTerminalKind::BranchEqual &&
            merged_branch.queue_candidates.size() == 1U &&
            merged_branch.queue_candidates[0].pc == kBase + 8U &&
            merged_branch.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::BranchTaken,
                    pd::RootedEdgeKind::BranchFallthrough},
        "equal branch successors were not merged deterministically");

  const auto merged_likely_branch = plan_words(
      kBase, {branch_word(20U, 2U, 3U, 1), 0U},
      "frontier_beql_merge");
  check(merged_likely_branch.succeeded() &&
            merged_likely_branch.terminal.has_value() &&
            merged_likely_branch.terminal->kind ==
                pr::CMainTerminalKind::BranchEqualLikely &&
            merged_likely_branch.queue_candidates.size() == 1U &&
            merged_likely_branch.queue_candidates[0].pc == kBase + 8U &&
            merged_likely_branch.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::LikelyBranchTaken,
                    pd::RootedEdgeKind::LikelyBranchAnnulFallthrough},
        "equal BEQL successors lost likely-specific provenance");

  const auto negative_likely_branch = plan_words(
      kBase, {0U, 0U, branch_word(21U, 2U, 3U, -2), 0U},
      "frontier_bnel_negative");
  check(negative_likely_branch.succeeded() &&
            negative_likely_branch.terminal->kind ==
                pr::CMainTerminalKind::BranchNotEqualLikely &&
            negative_likely_branch.terminal->terminal_pc == kBase + 8U &&
            negative_likely_branch.terminal->direct_target_pc ==
                std::optional<std::uint32_t>(kBase + 4U) &&
            negative_likely_branch.terminal->fallthrough_pc ==
                std::optional<std::uint32_t>(kBase + 16U) &&
            negative_likely_branch.queue_candidates.size() == 2U,
        "negative BNEL target or annul frontier evidence was not exact");

  const auto negative_branch = plan_words(
      kBase, {0U, 0U, branch_word(5U, 2U, 3U, -2), 0U},
      "frontier_bne_negative");
  check(negative_branch.succeeded() &&
            negative_branch.terminal->kind ==
                pr::CMainTerminalKind::BranchNotEqual &&
            negative_branch.terminal->terminal_pc == kBase + 8U &&
            negative_branch.terminal->direct_target_pc ==
                std::optional<std::uint32_t>(kBase + 4U) &&
            negative_branch.terminal->fallthrough_pc ==
                std::optional<std::uint32_t>(kBase + 16U) &&
            negative_branch.queue_candidates.size() == 2U,
        "negative BNE target or fallthrough evidence was not exact");
  const auto wrapping_branch = plan_words(
      0U, {branch_word(5U, 2U, 3U, -2), 0U}, "frontier_bne_wrap");
  check(wrapping_branch.succeeded() &&
            wrapping_branch.terminal->direct_target_pc ==
                std::optional<std::uint32_t>(0xfffffffcU) &&
            wrapping_branch.queue_candidates.size() == 1U &&
            wrapping_branch.queue_candidates[0].pc == 8U &&
            wrapping_branch.unresolved_edges.size() == 1U &&
            wrapping_branch.unresolved_edges[0].target_pc ==
                std::optional<std::uint32_t>(0xfffffffcU) &&
            wrapping_branch.unresolved_edges[0].resolution ==
                pd::RootedEdgeResolution::OutsideLoadedImage,
        "wrapping branch arithmetic lost its exact static evidence");

  const auto jr =
      plan_words(kBase, {jr_word(7U), 0U}, "frontier_jr");
  check(jr.succeeded() && jr.queue_candidates.empty() &&
            jr.unresolved_edges.size() == 1U &&
            jr.unresolved_edges[0].kind ==
                pd::RootedEdgeKind::IndirectJumpTarget &&
            jr.unresolved_edges[0].resolution ==
                pd::RootedEdgeResolution::DynamicTarget &&
            jr.unresolved_edges[0].target_register ==
                std::optional<std::uint8_t>(7U) &&
            jr.unresolved_edges[0].source_terminal_pc == kBase &&
            jr.unresolved_edges[0].parent_edge_provenance ==
                jr.request.identity.edge,
        "JR invented a static successor");

  const auto jalr = plan_words(
      kBase, {jalr_word(7U, 31U), 0U}, "frontier_jalr");
  check(jalr.succeeded() && jalr.queue_candidates.size() == 1U &&
            jalr.queue_candidates[0].pc == kBase + 8U &&
            jalr.unresolved_edges.size() == 1U &&
            jalr.unresolved_edges[0].kind ==
                pd::RootedEdgeKind::IndirectCallTarget &&
            jalr.unresolved_edges[0].target_register ==
                std::optional<std::uint8_t>(7U) &&
            jalr.unresolved_edges[0].link_register ==
                std::optional<std::uint8_t>(31U),
        "JALR lost its dynamic target or static link continuation");

  const auto jalr_no_link = plan_words(
      kBase, {jalr_word(7U, 0U), 0U}, "frontier_jalr_no_link");
  check(jalr_no_link.succeeded() &&
            jalr_no_link.queue_candidates.empty() &&
            jalr_no_link.unresolved_edges.size() == 1U &&
            !jalr_no_link.terminal->link_continuation_pc.has_value(),
        "JALR to r0 invented a call continuation");
  const auto jalr_same_register = plan_words(
      kBase, {jalr_word(7U, 7U), 0U}, "frontier_jalr_same_register");
  check(jalr_same_register.succeeded() &&
            jalr_same_register.queue_candidates.size() == 1U &&
            jalr_same_register.unresolved_edges.size() == 1U &&
            jalr_same_register.unresolved_edges[0].target_register ==
                std::optional<std::uint8_t>(7U) &&
            jalr_same_register.unresolved_edges[0].link_register ==
                std::optional<std::uint8_t>(7U),
        "JALR rs==rd was constant-folded or lost link evidence");

  const auto bss = plan_words(
      kBase, {jump_word(2U, kBase + 0x20U), 0U}, "frontier_bss");
  check(bss.succeeded() && bss.queue_candidates.empty() &&
            bss.unresolved_edges.size() == 1U &&
            bss.unresolved_edges[0].resolution ==
                pd::RootedEdgeResolution::NotFileBacked,
        "BSS direct target was queued as executable code");
  const auto rw = plan_words(
      kBase, {jump_word(2U, kBase + 0x1000U), 0U}, "frontier_rw");
  check(rw.succeeded() && rw.queue_candidates.empty() &&
            rw.unresolved_edges.size() == 1U &&
            rw.unresolved_edges[0].resolution ==
                pd::RootedEdgeResolution::NonExecutable,
        "non-executable direct target was queued");
  const auto outside = plan_words(
      kBase, {jump_word(2U, kBase + 0x2000U), 0U}, "frontier_outside");
  check(outside.succeeded() && outside.queue_candidates.empty() &&
            outside.unresolved_edges.size() == 1U &&
            outside.unresolved_edges[0].resolution ==
                pd::RootedEdgeResolution::OutsideLoadedImage,
        "outside direct target was queued");

  constexpr std::uint32_t kBoundaryBase = 0x0ffffff8U;
  const auto region_crossing = plan_words(
      kBoundaryBase,
      {0U, jump_word(2U, 0x10000020U), 0U}, "frontier_j_region");
  check(region_crossing.succeeded() && region_crossing.terminal.has_value() &&
            region_crossing.terminal->terminal_pc == 0x0ffffffcU &&
            region_crossing.terminal->direct_target_pc ==
                std::optional<std::uint32_t>(0x10000020U),
        "J target did not use the high region bits of terminal PC plus four");
}

void rooted_child_planning() {
  constexpr std::uint32_t kBase = 0x08810000U;
  auto loaded = representative_image(kBase);
  loaded.segments[0].file_size = 0x40U;
  put_word(loaded.segments[0], 0U,
           jump_word(3U, kBase + 0x20U));
  put_word(loaded.segments[0], 1U, 0U);
  put_word(loaded.segments[0], 2U,
           jump_word(2U, kBase + 0x18U));
  put_word(loaded.segments[0], 3U, 0U);
  put_word(loaded.segments[0], 8U,
           jump_word(2U, kBase + 0x30U));
  put_word(loaded.segments[0], 9U, 0U);
  const auto catalog = pd::catalog_prx_entries(
      loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  const auto parent = pd::plan_rooted_main_block(
      loaded, catalog, kBase, identity("child_parent"));
  check(parent.succeeded() && parent.queue_candidates.size() == 2U,
        "synthetic child parent did not expose its exact frontier");
  const auto call_target = std::find_if(
      parent.queue_candidates.begin(), parent.queue_candidates.end(),
      [kBase](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == kBase + 0x20U;
      });
  const auto continuation = std::find_if(
      parent.queue_candidates.begin(), parent.queue_candidates.end(),
      [kBase](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == kBase + 8U;
      });
  check(call_target != parent.queue_candidates.end() &&
            continuation != parent.queue_candidates.end(),
        "synthetic parent frontier lost target or continuation");

  const auto child = pd::plan_one_rooted_child_block(
      loaded, catalog, parent, *call_target, "child_target");
  const std::vector<std::uint32_t> expected_child{
      jump_word(2U, kBase + 0x30U), 0U};
  check(child.succeeded() &&
            child.request.base_pc == kBase + 0x20U &&
            child.request.words == expected_child &&
            child.request.identity.symbol_stem == "child_target" &&
            child.request.identity.module ==
                parent.request.identity.module &&
            child.request.identity.segment ==
                parent.request.identity.segment &&
            child.request.identity.edge.rfind(
                "prx-child-v1:parent=", 0U) == 0U &&
            child.request.identity.edge.find(";pseg=") !=
                std::string::npos &&
            child.request.identity.edge.find(
                ";entry=08810000;from=08810000;"
                "word=0e204008;to=08810020;"
                "count=00000001;k=01") != std::string::npos &&
            child.request.identity.post_relocation_digest ==
                call_target->post_relocation_digest &&
            child.request.identity.last_executable_writer ==
                call_target->last_executable_writer &&
            child.request.identity.instruction_visibility_epoch ==
                call_target->instruction_visibility_epoch &&
            child.queue_candidates.size() == 1U &&
            child.queue_candidates[0].pc == kBase + 0x30U,
        "one rooted child lost exact words, identity, or frontier");
  pr::CMainBlockRequest direct_child{
      expected_child, kBase + 0x20U, child.request.identity, false, 0U};
  check(pr::emit_main_block_c(child.request).source ==
            pr::emit_main_block_c(direct_child).source,
        "one rooted child did not emit byte-identically to direct input");

  const auto exclusive_end_child =
      pd::plan_one_rooted_child_block(
          loaded, catalog, parent, *continuation,
          "child_at_parent_end");
  check(exclusive_end_child.succeeded() &&
            exclusive_end_child.request.base_pc == kBase + 8U,
        "candidate at the parent exclusive end was rejected");

  const auto expect_invalid_parent =
      [&](pd::RootedMainBlockPlan changed,
          const std::string& field) {
        const auto rejected = pd::plan_one_rooted_child_block(
            loaded, catalog, changed, *call_target,
            "invalid_parent_child");
        check(rejected.status ==
                  pd::RootedChildBlockPlanStatus::InvalidParent &&
                  rejected.request.words.empty() &&
                  !rejected.terminal.has_value() &&
                  rejected.queue_candidates.empty() &&
                  rejected.unresolved_edges.empty(),
              "mutated parent " + field +
                  " exposed child authority");
      };
  auto changed_parent = parent;
  changed_parent.request.words[0] ^= 4U;
  expect_invalid_parent(changed_parent, "word");
  changed_parent = parent;
  changed_parent.terminal->raw_word ^= 4U;
  expect_invalid_parent(changed_parent, "terminal");
  changed_parent = parent;
  changed_parent.queue_candidates[0].pc += 4U;
  expect_invalid_parent(changed_parent, "frontier");
  changed_parent = parent;
  changed_parent.unresolved_edges.push_back({});
  expect_invalid_parent(changed_parent, "unresolved edge");
  changed_parent = parent;
  changed_parent.grammar_diagnostic.message += "-stale";
  expect_invalid_parent(changed_parent, "diagnostic");

  const auto expect_invalid_candidate =
      [&](pd::RootedQueueCandidate changed,
          const std::string& field) {
        const auto rejected = pd::plan_one_rooted_child_block(
            loaded, catalog, parent, changed,
            "invalid_candidate_child");
        check(rejected.status ==
                  pd::RootedChildBlockPlanStatus::InvalidCandidate &&
                  rejected.request.words.empty() &&
                  !rejected.terminal.has_value(),
              "mutated candidate " + field +
                  " gained child authority");
      };
  auto changed_candidate = *call_target;
  changed_candidate.pc += 4U;
  expect_invalid_candidate(changed_candidate, "PC");
  changed_candidate = *call_target;
  changed_candidate.segment.flags ^= pb::kElfProgramFlagWritable;
  expect_invalid_candidate(changed_candidate, "segment");
  changed_candidate = *call_target;
  changed_candidate.origins.push_back(
      pd::RootedEdgeKind::BranchTaken);
  expect_invalid_candidate(changed_candidate, "origins");
  changed_candidate = *call_target;
  changed_candidate.parent_edge_provenance += "-stale";
  expect_invalid_candidate(changed_candidate, "parent edge");
  changed_candidate = *call_target;
  changed_candidate.post_relocation_digest += "-stale";
  expect_invalid_candidate(changed_candidate, "digest");
  changed_candidate = *call_target;
  changed_candidate.last_executable_writer += "-stale";
  expect_invalid_candidate(changed_candidate, "writer");
  changed_candidate = *call_target;
  ++changed_candidate.instruction_visibility_epoch;
  expect_invalid_candidate(changed_candidate, "epoch");
  changed_candidate = *call_target;
  changed_candidate.source_terminal_pc += 4U;
  expect_invalid_candidate(changed_candidate, "source terminal");

  check(pd::plan_one_rooted_child_block(
            loaded, catalog, parent, *call_target, "Invalid-Stem")
                .status ==
            pd::RootedChildBlockPlanStatus::InvalidRequest,
        "invalid child symbol stem was admitted");
  check(pd::plan_one_rooted_child_block(
            loaded, catalog, parent, *call_target,
            parent.request.identity.symbol_stem)
                .status ==
            pd::RootedChildBlockPlanStatus::InvalidRequest,
        "parent symbol was reused for a child");

  auto self_loaded = representative_image(kBase);
  self_loaded.segments[0].file_size = 0x40U;
  put_word(self_loaded.segments[0], 0U, jump_word(2U, kBase));
  put_word(self_loaded.segments[0], 1U, 0U);
  const auto self_catalog = pd::catalog_prx_entries(
      self_loaded, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  const auto self_parent = pd::plan_rooted_main_block(
      self_loaded, self_catalog, kBase, identity("self_parent"));
  const auto self_result = pd::plan_one_rooted_child_block(
      self_loaded, self_catalog, self_parent,
      self_parent.queue_candidates.front(), "self_child");
  check(self_result.status ==
                pd::RootedChildBlockPlanStatus::ExistingParent &&
            self_result.existing_pc ==
                std::optional<std::uint32_t>(kBase) &&
            self_result.request.words.empty(),
        "self-loop minted a duplicate child block");

  auto delay_loaded = representative_image(kBase);
  delay_loaded.segments[0].file_size = 0x40U;
  put_word(delay_loaded.segments[0], 0U,
           jump_word(2U, kBase + 4U));
  put_word(delay_loaded.segments[0], 1U, 0U);
  const auto delay_catalog = pd::catalog_prx_entries(
      delay_loaded, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  const auto delay_parent = pd::plan_rooted_main_block(
      delay_loaded, delay_catalog, kBase,
      identity("delay_parent"));
  check(pd::plan_one_rooted_child_block(
            delay_loaded, delay_catalog, delay_parent,
            delay_parent.queue_candidates.front(), "delay_child")
                .status ==
            pd::RootedChildBlockPlanStatus::OverlapsParent,
        "explicit target at a parent delay PC bypassed split handling");

  auto backward_loaded = representative_image(kBase);
  backward_loaded.segments[0].file_size = 0x40U;
  put_word(backward_loaded.segments[0], 1U, 0U);
  put_word(backward_loaded.segments[0], 2U,
           jump_word(2U, kBase + 4U));
  put_word(backward_loaded.segments[0], 3U, 0U);
  const auto backward_catalog = pd::catalog_prx_entries(
      backward_loaded, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  const auto backward_parent = pd::plan_rooted_main_block(
      backward_loaded, backward_catalog, kBase + 8U,
      identity("backward_parent"));
  check(pd::plan_one_rooted_child_block(
            backward_loaded, backward_catalog, backward_parent,
            backward_parent.queue_candidates.front(),
            "backward_child")
                .status ==
            pd::RootedChildBlockPlanStatus::OverlapsParent,
        "backward child crossing the parent bypassed split handling");

  auto alias_required_loaded = representative_image(kBase);
  put_word(alias_required_loaded.segments[0], 0U,
           branch_word(4U, 2U, 3U, 2));
  put_word(alias_required_loaded.segments[0], 1U, 0U);
  put_word(alias_required_loaded.segments[0], 2U, 0x24020001U);
  put_word(alias_required_loaded.segments[0], 3U,
           jump_word(2U, kBase + 0x1cU));
  put_word(alias_required_loaded.segments[0], 4U, 0U);
  const auto alias_required_catalog = pd::catalog_prx_entries(
      alias_required_loaded, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  const auto alias_required_parent = pd::plan_rooted_main_block(
      alias_required_loaded, alias_required_catalog, kBase,
      identity("alias_required_parent"));
  check(alias_required_parent.succeeded() &&
            alias_required_parent.queue_candidates.size() == 2U &&
            alias_required_parent.queue_candidates[0].pc ==
                kBase + 8U &&
            alias_required_parent.queue_candidates[1].pc ==
                kBase + 12U,
        "synthetic overlapping siblings lost their exact parent frontier");
  for (std::size_t index = 0U; index < 2U; ++index) {
    const auto rejected = pd::plan_one_rooted_child_block(
        alias_required_loaded, alias_required_catalog,
        alias_required_parent,
        alias_required_parent.queue_candidates[index],
        "alias_required_child_" + std::to_string(index));
    check(rejected.status ==
                  pd::RootedChildBlockPlanStatus::RequiresAliasGroup &&
              rejected.request.words.empty() &&
              !rejected.terminal.has_value() &&
              rejected.queue_candidates.empty() &&
              rejected.unresolved_edges.empty(),
          "one-child seam independently owned an overlapping sibling");
  }
  const auto root_alias_group = pd::plan_two_rooted_alias_group(
      alias_required_loaded, alias_required_catalog,
      alias_required_parent, "root_alias_group",
      {{kBase + 12U, "root_alias_entry_high"},
       {kBase + 8U, "root_alias_entry_low"}});
  const std::vector<std::uint32_t> expected_root_alias_words{
      0x24020001U, jump_word(2U, kBase + 0x1cU), 0U};
  check(root_alias_group.succeeded() &&
            root_alias_group.shared_request.base_pc == kBase + 8U &&
            root_alias_group.shared_request.words ==
                expected_root_alias_words &&
            root_alias_group.entries.size() == 2U &&
            root_alias_group.entries[0].candidate.pc == kBase + 8U &&
            root_alias_group.entries[0].word_offset == 0U &&
            root_alias_group.entries[1].candidate.pc == kBase + 12U &&
            root_alias_group.entries[1].word_offset == 1U &&
            root_alias_group.queue_candidates.size() == 1U &&
            root_alias_group.queue_candidates[0].pc ==
                kBase + 0x1cU,
        "direct root siblings were not consumed as one exact alias group");
  const auto ordered_root_alias_group =
      pd::plan_two_rooted_alias_group(
          alias_required_loaded, alias_required_catalog,
          alias_required_parent, "root_alias_group",
          {{kBase + 8U, "root_alias_entry_low"},
           {kBase + 12U, "root_alias_entry_high"}});
  check(ordered_root_alias_group.succeeded() &&
            ordered_root_alias_group.shared_request.identity.edge ==
                root_alias_group.shared_request.identity.edge &&
            ordered_root_alias_group.entries[0].identity.symbol_stem ==
                root_alias_group.entries[0].identity.symbol_stem &&
            ordered_root_alias_group.entries[1].identity.symbol_stem ==
                root_alias_group.entries[1].identity.symbol_stem,
        "direct root alias planning depends on symbol-map order");
  auto stale_alias_required_parent = alias_required_parent;
  stale_alias_required_parent.request.words[0] ^= 4U;
  const auto stale_root_alias_group = pd::plan_two_rooted_alias_group(
      alias_required_loaded, alias_required_catalog,
      stale_alias_required_parent, "stale_root_alias_group",
      {{kBase + 8U, "stale_root_alias_entry_low"},
       {kBase + 12U, "stale_root_alias_entry_high"}});
  check(stale_root_alias_group.status ==
                pd::RootedAliasGroupPlanStatus::InvalidRoot &&
            stale_root_alias_group.shared_request.words.empty() &&
            stale_root_alias_group.entries.empty() &&
            stale_root_alias_group.queue_candidates.empty(),
        "stale root exposed direct alias-group authority");

  auto unsupported_loaded = loaded;
  put_word(unsupported_loaded.segments[0], 8U, 0xffffffffU);
  const auto unsupported_catalog = pd::catalog_prx_entries(
      unsupported_loaded, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  const auto unsupported_parent = pd::plan_rooted_main_block(
      unsupported_loaded, unsupported_catalog, kBase,
      identity("unsupported_child_parent"));
  const auto unsupported_target = std::find_if(
      unsupported_parent.queue_candidates.begin(),
      unsupported_parent.queue_candidates.end(),
      [kBase](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == kBase + 0x20U;
      });
  const auto unsupported_child =
      pd::plan_one_rooted_child_block(
          unsupported_loaded, unsupported_catalog,
          unsupported_parent, *unsupported_target,
          "unsupported_child");
  check(unsupported_child.status ==
                pd::RootedChildBlockPlanStatus::InvalidBlock &&
            unsupported_child.request.words.empty() &&
            !unsupported_child.terminal.has_value() &&
            unsupported_child.queue_candidates.empty(),
        "unsupported authorized child exposed a partial plan");

  auto cross_segment = representative_image(kBase);
  cross_segment.segments[0].file_size = 0x40U;
  cross_segment.segments[1].flags = kRx;
  put_word(cross_segment.segments[0], 0U,
           jump_word(2U, kBase + 0x1000U));
  put_word(cross_segment.segments[0], 1U, 0U);
  put_word(cross_segment.segments[1], 0U,
           jump_word(2U, kBase + 0x1010U));
  put_word(cross_segment.segments[1], 1U, 0U);
  const auto cross_catalog = pd::catalog_prx_entries(
      cross_segment, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  const auto cross_parent = pd::plan_rooted_main_block(
      cross_segment, cross_catalog, kBase,
      identity("cross_segment_parent"));
  const auto cross_child = pd::plan_one_rooted_child_block(
      cross_segment, cross_catalog, cross_parent,
      cross_parent.queue_candidates.front(),
      "cross_segment_child");
  auto changed_parent_segment = cross_segment;
  changed_parent_segment.segments[0].flags |=
      pb::kElfProgramFlagWritable;
  const auto changed_cross_catalog = pd::catalog_prx_entries(
      changed_parent_segment, pd::PrxEntryCore::Main,
      pd::PrxEntryProfile::Main);
  const auto changed_cross_parent = pd::plan_rooted_main_block(
      changed_parent_segment, changed_cross_catalog, kBase,
      identity("cross_segment_parent"));
  const auto changed_cross_child =
      pd::plan_one_rooted_child_block(
          changed_parent_segment, changed_cross_catalog,
          changed_cross_parent,
          changed_cross_parent.queue_candidates.front(),
          "cross_segment_child");
  check(cross_child.succeeded() && changed_cross_child.succeeded() &&
            cross_child.request.identity.post_relocation_digest ==
                changed_cross_child.request.identity
                    .post_relocation_digest &&
            cross_child.request.identity.segment ==
                changed_cross_child.request.identity.segment &&
            cross_parent.request.identity.segment !=
                changed_cross_parent.request.identity.segment &&
            cross_child.request.identity.edge !=
                changed_cross_child.request.identity.edge,
        "child identity ignored authoritative parent segment metadata");
}

void real_cpu_branch_module_entry_is_planned() {
  constexpr std::uint32_t kLoadBase = 0x08804000U;
  constexpr std::uint32_t kEntry = 0x088040acU;
  const std::vector<std::uint32_t> expected{
      0x3c020000U, 0x27bdfff0U, 0x24420000U,
      0xafb10008U, 0xafb00004U, 0xafbf000cU,
      0x00808021U, 0x10400009U, 0x00a08821U};
  const auto loaded = pb::PrxImage::from_file(PSP_CPU_BRANCH_PRX).load(kLoadBase);
  const auto catalog = pd::catalog_prx_entries(
      loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  auto root_identity = identity("cpu_branch_root");
  const auto planned = pd::plan_rooted_main_block(
      loaded, catalog, kEntry, root_identity);
  const auto catalog_entry = std::find_if(
      catalog.entries.begin(), catalog.entries.end(),
      [](const pd::PrxEntry& entry) { return entry.pc == kEntry; });
  check(catalog_entry != catalog.entries.end(),
        "real cpu_branch module entry disappeared before planning");
  const auto canonical =
      pd::canonical_prx_root_identity(*catalog_entry);
  check(planned.succeeded() && planned.request.words == expected &&
            planned.request.identity.module ==
                canonical.identity.module &&
            planned.request.identity.segment ==
                canonical.identity.segment &&
            planned.request.identity.edge ==
                canonical.identity.edge &&
            planned.request.identity.module.rfind(
                "prx-module-v1:name=", 0U) == 0U &&
            planned.request.identity.segment.rfind(
                "prx-ptload-v1:", 0U) == 0U &&
            planned.request.identity.edge.rfind(
                "prx-root-v1:", 0U) == 0U &&
            planned.terminal.has_value() &&
            planned.terminal->kind ==
                pr::CMainTerminalKind::BranchEqual &&
            planned.terminal->terminal_pc == 0x088040c8U &&
            planned.terminal->direct_target_pc ==
                std::optional<std::uint32_t>(0x088040f0U) &&
            planned.terminal->fallthrough_pc ==
                std::optional<std::uint32_t>(0x088040d0U) &&
            planned.queue_candidates.size() == 2U &&
            planned.queue_candidates[0].pc == 0x088040d0U &&
            planned.queue_candidates[1].pc == 0x088040f0U &&
            planned.unresolved_edges.empty(),
        "real cpu_branch module-entry plan lost its exact relocated words: " +
            planned.diagnostic + " / " +
            planned.grammar_diagnostic.message);
  pr::CMainBlockRequest direct{expected, kEntry, planned.request.identity,
                               false, 0U};
  check(pr::emit_main_block_c(planned.request).source ==
            pr::emit_main_block_c(direct).source,
        "real module-entry plan does not emit byte-identically to direct request");

  const auto fallthrough = std::find_if(
      planned.queue_candidates.begin(), planned.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x088040d0U;
      });
  const auto taken = std::find_if(
      planned.queue_candidates.begin(), planned.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x088040f0U;
      });
  check(fallthrough != planned.queue_candidates.end() &&
            taken != planned.queue_candidates.end(),
        "real module-entry frontier candidates disappeared");
  const auto fallthrough_child =
      pd::plan_one_rooted_child_block(
          loaded, catalog, planned, *fallthrough,
          "cpu_branch_root_fallthrough");
  check(fallthrough_child.succeeded() &&
            fallthrough_child.request.base_pc == 0x088040d0U &&
            fallthrough_child.terminal.has_value() &&
            fallthrough_child.terminal->kind ==
                pr::CMainTerminalKind::Call &&
            fallthrough_child.request.identity.edge.rfind(
                "prx-child-v1:", 0U) == 0U,
        "real module-entry fallthrough child was not planned exactly");
  const auto taken_child = pd::plan_one_rooted_child_block(
      loaded, catalog, planned, *taken,
      "cpu_branch_root_taken");
  const std::vector<std::uint32_t> expected_taken_child{
      0x3c060000U, 0x24c20000U, 0x50400002U, 0x24060020U};
  check(taken_child.succeeded() &&
            taken_child.request.base_pc == 0x088040f0U &&
            taken_child.request.words == expected_taken_child &&
            taken_child.terminal.has_value() &&
            taken_child.terminal->kind ==
                pr::CMainTerminalKind::BranchEqualLikely &&
            taken_child.terminal->terminal_pc == 0x088040f8U &&
            taken_child.terminal->delay_pc == 0x088040fcU &&
            taken_child.terminal->fallthrough_pc ==
                std::optional<std::uint32_t>(0x08804100U) &&
            taken_child.terminal->direct_target_pc ==
                std::optional<std::uint32_t>(0x08804104U) &&
            taken_child.queue_candidates.size() == 2U &&
            taken_child.queue_candidates[0].pc == 0x08804100U &&
            taken_child.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::LikelyBranchAnnulFallthrough} &&
            taken_child.queue_candidates[1].pc == 0x08804104U &&
            taken_child.queue_candidates[1].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::LikelyBranchTaken} &&
            taken_child.unresolved_edges.empty(),
        "real BEQL child lost its exact likely frontier: " +
            taken_child.diagnostic + " / " +
            taken_child.grammar_diagnostic.message);
  pr::CMainBlockRequest direct_taken_child{
      expected_taken_child, 0x088040f0U, taken_child.request.identity,
      false, 0U};
  check(pr::emit_main_block_c(taken_child.request).source ==
            pr::emit_main_block_c(direct_taken_child).source,
        "real BEQL child plan does not emit byte-identically to its request");

  const auto alias_symbols = std::vector<pd::RootedAliasSymbolBinding>{
      {0x08804100U, "cpu_branch_alias_host"},
      {0x08804104U, "cpu_branch_alias_entry"}};
  const auto alias_group = pd::plan_two_rooted_child_alias_group(
      loaded, catalog, planned, *taken, taken_child,
      "cpu_branch_alias_group", alias_symbols);
  const std::vector<std::uint32_t> expected_alias_host{
      0x8cc60000U, 0x3c080882U, 0x2502cb0cU,
      0x50400002U, 0x00004021U};
  check(alias_group.succeeded() &&
            alias_group.shared_request.base_pc == 0x08804100U &&
            alias_group.shared_request.words == expected_alias_host &&
            alias_group.shared_request.identity.edge.rfind(
                "prx-alias-group-v1:", 0U) == 0U &&
            alias_group.terminal.has_value() &&
            alias_group.terminal->kind ==
                pr::CMainTerminalKind::BranchEqualLikely &&
            alias_group.terminal->terminal_pc == 0x0880410cU &&
            alias_group.terminal->delay_pc == 0x08804110U &&
            alias_group.terminal->fallthrough_pc ==
                std::optional<std::uint32_t>(0x08804114U) &&
            alias_group.terminal->direct_target_pc ==
                std::optional<std::uint32_t>(0x08804118U) &&
            alias_group.entries.size() == 2U &&
            alias_group.entries[0].candidate.pc == 0x08804100U &&
            alias_group.entries[0].word_offset == 0U &&
            alias_group.entries[0].identity.symbol_stem ==
                "cpu_branch_alias_host" &&
            alias_group.entries[0].identity.edge.rfind(
                "prx-alias-entry-v1:", 0U) == 0U &&
            alias_group.entries[1].candidate.pc == 0x08804104U &&
            alias_group.entries[1].word_offset == 1U &&
            alias_group.entries[1].identity.symbol_stem ==
                "cpu_branch_alias_entry" &&
            alias_group.entries[1].identity.edge.rfind(
                "prx-alias-entry-v1:", 0U) == 0U &&
            alias_group.queue_candidates.size() == 2U &&
            alias_group.queue_candidates[0].pc == 0x08804114U &&
            alias_group.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::
                        LikelyBranchAnnulFallthrough} &&
            alias_group.queue_candidates[1].pc == 0x08804118U &&
            alias_group.queue_candidates[1].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::LikelyBranchTaken} &&
            alias_group.unresolved_edges.empty(),
        "real two-entry alias group lost its exact shared host: " +
            alias_group.diagnostic + " / " +
            alias_group.grammar_diagnostic.message);
  check(alias_group.shared_request.identity.edge.find(
            ";begin=08804100;end=08804114;count=00000002") !=
            std::string::npos &&
            alias_group.shared_request.identity.edge.find(
                ";e=pc=08804100") != std::string::npos &&
            alias_group.shared_request.identity.edge.find(
                ";e=pc=08804104") != std::string::npos,
        "alias-group v1 identity omitted its host range or entry cohort");
  const auto alias_suffix =
      std::vector<std::uint32_t>(expected_alias_host.begin() + 1,
                                 expected_alias_host.end());
  check(alias_suffix ==
            std::vector<std::uint32_t>{
                0x3c080882U, 0x2502cb0cU,
                0x50400002U, 0x00004021U},
        "real interior alias is no longer the exact host suffix");

  auto permuted_symbols = alias_symbols;
  std::reverse(permuted_symbols.begin(), permuted_symbols.end());
  const auto permuted_group =
      pd::plan_two_rooted_child_alias_group(
          loaded, catalog, planned, *taken, taken_child,
          "cpu_branch_alias_group", permuted_symbols);
  check(permuted_group.succeeded() &&
            permuted_group.shared_request.identity.edge ==
                alias_group.shared_request.identity.edge &&
            permuted_group.shared_request.words ==
                alias_group.shared_request.words &&
            permuted_group.entries[0].identity.symbol_stem ==
                alias_group.entries[0].identity.symbol_stem &&
            permuted_group.entries[1].identity.symbol_stem ==
                alias_group.entries[1].identity.symbol_stem,
        "alias-group planning depends on caller symbol-map order");

  const auto alias_fallthrough = std::find_if(
      alias_group.queue_candidates.begin(),
      alias_group.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x08804114U;
      });
  const auto alias_taken = std::find_if(
      alias_group.queue_candidates.begin(),
      alias_group.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x08804118U;
      });
  check(alias_fallthrough != alias_group.queue_candidates.end() &&
            alias_taken != alias_group.queue_candidates.end(),
        "real alias-group frontier candidates disappeared");
  for (const auto* candidate : {&*alias_fallthrough, &*alias_taken}) {
    const auto rejected =
        pd::plan_one_rooted_alias_group_child_block(
            loaded, catalog, planned, *taken, taken_child,
            alias_group, *candidate, "cpu_branch_post_alias_child");
    check(rejected.status ==
                  pd::RootedChildBlockPlanStatus::RequiresAliasGroup &&
              rejected.request.words.empty() &&
              !rejected.terminal.has_value() &&
              rejected.queue_candidates.empty() &&
              rejected.unresolved_edges.empty(),
          "post-alias one-child seam independently owned an overlapping "
          "sibling");
  }

  const auto nested_alias_group =
      pd::plan_two_rooted_nested_alias_group(
          loaded, catalog, planned, *taken, taken_child,
          alias_group, "cpu_branch_nested_alias_group",
          {{0x08804118U, "cpu_branch_nested_alias_entry"},
           {0x08804114U, "cpu_branch_nested_alias_host"}});
  const std::vector<std::uint32_t> expected_nested_alias_host{
      0x8d08cb0cU, 0x3c030000U, 0x24620000U,
      0x10400003U, 0x3c070004U};
  check(nested_alias_group.succeeded() &&
            nested_alias_group.shared_request.base_pc ==
                0x08804114U &&
            nested_alias_group.shared_request.words ==
                expected_nested_alias_host &&
            nested_alias_group.terminal.has_value() &&
            nested_alias_group.terminal->kind ==
                pr::CMainTerminalKind::BranchEqual &&
            nested_alias_group.terminal->terminal_pc ==
                0x08804120U &&
            nested_alias_group.terminal->delay_pc ==
                0x08804124U &&
            nested_alias_group.entries.size() == 2U &&
            nested_alias_group.entries[0].candidate.pc ==
                0x08804114U &&
            nested_alias_group.entries[0].word_offset == 0U &&
            nested_alias_group.entries[1].candidate.pc ==
                0x08804118U &&
            nested_alias_group.entries[1].word_offset == 1U &&
            nested_alias_group.queue_candidates.size() == 2U &&
            nested_alias_group.queue_candidates[0].pc ==
                0x08804128U &&
            nested_alias_group.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::BranchFallthrough} &&
            nested_alias_group.queue_candidates[1].pc ==
                0x08804130U &&
            nested_alias_group.queue_candidates[1].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::BranchTaken} &&
            nested_alias_group.unresolved_edges.empty(),
        "real nested alias group lost BEQ+LUI host or frontier: " +
            nested_alias_group.diagnostic + " / " +
            nested_alias_group.grammar_diagnostic.message);
  check(pr::emit_main_block_c(
            nested_alias_group.shared_request).succeeded(),
        "real nested BEQ+LUI alias host did not emit");
  const auto permuted_nested_alias_group =
      pd::plan_two_rooted_nested_alias_group(
          loaded, catalog, planned, *taken, taken_child,
          alias_group, "cpu_branch_nested_alias_group",
          {{0x08804114U, "cpu_branch_nested_alias_host"},
           {0x08804118U, "cpu_branch_nested_alias_entry"}});
  check(permuted_nested_alias_group.succeeded() &&
            permuted_nested_alias_group.shared_request.identity.edge ==
                nested_alias_group.shared_request.identity.edge &&
            permuted_nested_alias_group.entries[0].identity.symbol_stem ==
                nested_alias_group.entries[0].identity.symbol_stem &&
            permuted_nested_alias_group.entries[1].identity.symbol_stem ==
                nested_alias_group.entries[1].identity.symbol_stem,
        "nested alias planning depends on caller symbol-map order");
  auto stale_parent_group = alias_group;
  stale_parent_group.entries[1].word_offset = 2U;
  const auto stale_nested_alias_group =
      pd::plan_two_rooted_nested_alias_group(
          loaded, catalog, planned, *taken, taken_child,
          stale_parent_group, "stale_nested_alias_group",
          {{0x08804114U, "stale_nested_alias_host"},
           {0x08804118U, "stale_nested_alias_entry"}});
  check(stale_nested_alias_group.status ==
                pd::RootedAliasGroupPlanStatus::InvalidParent &&
            stale_nested_alias_group.shared_request.words.empty() &&
            !stale_nested_alias_group.terminal.has_value() &&
            stale_nested_alias_group.entries.empty() &&
            stale_nested_alias_group.queue_candidates.empty(),
        "stale parent group exposed nested alias authority");

  const auto expect_alias_rejection =
      [&](const pd::RootedAliasGroupPlan& rejected,
          const pd::RootedAliasGroupPlanStatus status,
          const std::string& label) {
        check(rejected.status == status &&
                  rejected.shared_request.words.empty() &&
                  !rejected.terminal.has_value() &&
                  rejected.queue_candidates.empty() &&
                  rejected.unresolved_edges.empty() &&
                  rejected.entries.empty(),
              label + " exposed a partial alias group");
      };
  auto stale_root = planned;
  stale_root.request.words[0] ^= 1U;
  expect_alias_rejection(
      pd::plan_two_rooted_child_alias_group(
          loaded, catalog, stale_root, *taken, taken_child,
          "cpu_branch_alias_group", alias_symbols),
      pd::RootedAliasGroupPlanStatus::InvalidRoot,
      "stale alias-group root");
  auto stale_parent_candidate = *taken;
  stale_parent_candidate.origins.push_back(
      pd::RootedEdgeKind::CallTarget);
  expect_alias_rejection(
      pd::plan_two_rooted_child_alias_group(
          loaded, catalog, planned, stale_parent_candidate,
          taken_child, "cpu_branch_alias_group", alias_symbols),
      pd::RootedAliasGroupPlanStatus::InvalidParentCandidate,
      "stale alias-group parent candidate");
  auto stale_parent = taken_child;
  stale_parent.terminal->raw_word ^= 1U;
  expect_alias_rejection(
      pd::plan_two_rooted_child_alias_group(
          loaded, catalog, planned, *taken, stale_parent,
          "cpu_branch_alias_group", alias_symbols),
      pd::RootedAliasGroupPlanStatus::InvalidParent,
      "stale alias-group parent");
  auto missing_symbol = alias_symbols;
  missing_symbol.pop_back();
  expect_alias_rejection(
      pd::plan_two_rooted_child_alias_group(
          loaded, catalog, planned, *taken, taken_child,
          "cpu_branch_alias_group", missing_symbol),
      pd::RootedAliasGroupPlanStatus::InvalidRequest,
      "missing alias symbol");
  auto duplicate_symbol = alias_symbols;
  duplicate_symbol[1].symbol_stem =
      duplicate_symbol[0].symbol_stem;
  expect_alias_rejection(
      pd::plan_two_rooted_child_alias_group(
          loaded, catalog, planned, *taken, taken_child,
          "cpu_branch_alias_group", duplicate_symbol),
      pd::RootedAliasGroupPlanStatus::InvalidRequest,
      "duplicate alias symbol");
  auto wrong_symbol_pc = alias_symbols;
  wrong_symbol_pc[1].pc += 4U;
  expect_alias_rejection(
      pd::plan_two_rooted_child_alias_group(
          loaded, catalog, planned, *taken, taken_child,
          "cpu_branch_alias_group", wrong_symbol_pc),
      pd::RootedAliasGroupPlanStatus::InvalidRequest,
      "wrong alias symbol PC");
}

void malformed_images_reject_atomically() {
  {
    auto loaded = representative_image(0x08810000U);
    loaded.segments[1].program_header_index =
        loaded.segments[0].program_header_index;
    expect_rejection(
        loaded, pd::PrxEntryCatalogStatus::InvalidImage,
        "duplicate original program-header identity");
  }
  {
    auto loaded = representative_image(0x08810000U);
    auto duplicate_zero =
        segment(0x09000000U, 0U, 0U, kRw, 2U);
    loaded.segments.push_back(std::move(duplicate_zero));
    expect_rejection(
        loaded, pd::PrxEntryCatalogStatus::InvalidImage,
        "duplicate original program-header identity");
  }
  {
    auto loaded = representative_image(0x08810000U);
    loaded.exports[0].function_addresses.pop_back();
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "cardinality");
  }
  {
    auto loaded = representative_image(0x08810000U);
    loaded.entry += 2U;
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "not four-byte aligned");
  }
  {
    pb::LoadedPrx loaded;
    loaded.entry = 0x1004U;
    loaded.segments.push_back(segment(0x1000U, 8U, 6U, kRx, 0U));
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "complete executable file-backed");
  }
  {
    pb::LoadedPrx loaded;
    loaded.entry = 0x1000U;
    loaded.segments.push_back(segment(0x1000U, 8U, 8U, kRw, 0U));
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "complete executable file-backed");
  }
  {
    pb::LoadedPrx loaded;
    loaded.entry = 0x1004U;
    loaded.segments.push_back(segment(0x1000U, 0x20U, 4U, kRx, 0U));
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "complete executable file-backed");
  }
  {
    pb::LoadedPrx loaded;
    loaded.entry = 0x3000U;
    loaded.segments.push_back(segment(0x1000U, 0x20U, 0x20U, kRx, 0U));
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "complete executable file-backed");
  }
  {
    pb::LoadedPrx loaded;
    loaded.entry = UINT32_MAX;
    loaded.segments.push_back(
        segment(0xfffffffcU, 8U, 8U, kRx, 0U));
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "wraps");
  }
  {
    pb::LoadedPrx loaded;
    loaded.entry = UINT32_MAX;
    loaded.segments.push_back(segment(0x1000U, 0x20U, 0x20U, kRx, 0U));
    loaded.segments.push_back(segment(0x1010U, 0x20U, 0x20U, kRw, 1U));
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "overlap");
  }
  {
    pb::LoadedPrx loaded;
    loaded.entry = UINT32_MAX;
    loaded.segments.push_back(segment(0x1000U, 4U, 8U, kRx, 0U));
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "file extent exceeds");
  }
  {
    const auto loaded = representative_image(0x08810000U);
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidRequest,
                     "core and execution profile disagree",
                     pd::PrxEntryCore::Main,
                     pd::PrxEntryProfile::MediaEngine);
  }
  {
    const auto loaded = representative_image(0x08810000U);
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidRequest,
                     "is invalid", static_cast<pd::PrxEntryCore>(2U),
                     static_cast<pd::PrxEntryProfile>(2U));
  }
  {
    auto loaded = representative_image(0x08810000U);
    loaded.segments[0].program_header_index.reset();
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "program-header identity");
  }
  {
    auto loaded = representative_image(0x08810000U);
    loaded.segments[0].attached_size =
        static_cast<std::uint32_t>(loaded.segments[0].bytes.size());
    loaded.segments[0].bytes.clear();
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "without a memory owner");
  }
  {
    auto loaded = representative_image(0x08810000U);
    loaded.memory = std::make_shared<CatalogMemoryOwner>();
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "storage disagrees");
  }
  {
    auto loaded = representative_image(0x08810000U);
    loaded.memory = std::make_shared<CatalogMemoryOwner>();
    for (auto& loaded_segment : loaded.segments) {
      loaded_segment.attached_size =
          static_cast<std::uint32_t>(loaded_segment.bytes.size());
    }
    expect_rejection(loaded, pd::PrxEntryCatalogStatus::InvalidImage,
                     "storage disagrees");
  }
}

}  // namespace

int main() {
  try {
    exact_order_merge_and_copy();
    sentinel_and_relocation_bases();
    attached_segments_retain_entry_evidence();
    real_cpu_branch_module_entry_is_cataloged();
    relocated_image_identity_is_canonical();
    canonical_root_identity_is_reversible();
    rooted_block_planning();
    rooted_frontier_classification();
    rooted_child_planning();
    real_cpu_branch_module_entry_is_planned();
    malformed_images_reject_atomically();
    std::cout << "PRX entry catalog tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "PRX entry catalog test failed: " << exception.what()
              << '\n';
    return EXIT_FAILURE;
  }
}
