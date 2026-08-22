#include "prx_entry_catalog.hpp"
#include "prx_image_identity.hpp"
#include "rooted_block_planner.hpp"

#include <algorithm>
#include <cctype>
#include <set>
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
  // The module entry is the image's only authoritative root. Pinning the
  // count matters because the rooted worklist is driven to static completion
  // from exactly this root: with one catalog entry, that closure covers every
  // root the catalog yields for this image, not merely the one chosen.
  check(catalog.entries.size() == 1U,
        "real cpu_branch catalog no longer yields exactly one root");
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

#ifdef PSP_FIRMWARE_THREADMAN
// Rooted discovery is driven to executed static completion on the
// pspautotests cpu_branch fixture, whose catalog yields exactly one root.
// Real firmware is a different scale and a different frontier, so pin where
// discovery actually stops there rather than inferring it.
//
// threadman.prx is loaded through the same loadcore REL2 dialect and kernel
// base the loader oracle uses, so this shares that test's relocation
// evidence. The dump is read only; nothing derived from it is written to the
// source or build tree.
//
// The stop is not an instruction-lowering gap this tranche could close. The
// obstruction is CFC0 (`0x40456800`, rs=2, rt=5, rd=13), a COP0 control
// transfer the ISA table deliberately admits as recognized-but-not-executable
// because its valid indices, read-only and reset-defined fields, and
// Main-versus-ME semantics are unresolved hardware behavior. That question is
// already queued as HW-COP0CTL-001 in docs/HARDWARE_ORACLE.md. Guessing it
// would invent behavior, so the frontier is recorded here instead.
void firmware_threadman_discovery_frontier() {
  constexpr std::uint32_t kKernelBase = 0x88000000U;
  constexpr std::size_t kFirmwareRoots = 169U;
  constexpr std::size_t kFrontierActions = 4U;
  constexpr std::size_t kFrontierNodes = 4U;
  constexpr std::uint32_t kFrontierWord = 0x40456800U;
  constexpr const char* kPrefix = "auto_threadman_frontier";

  const auto loaded =
      pb::PrxImage::from_file(PSP_FIRMWARE_THREADMAN,
                              pb::RelocationDialect::loadcore)
          .load(kKernelBase);
  const auto catalog = pd::catalog_prx_entries(
      loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(catalog.succeeded() && catalog.entries.size() == kFirmwareRoots,
        "firmware threadman catalog root inventory changed: " +
            std::to_string(catalog.entries.size()));

  // The obstruction word must be a CFC0 encoding, not merely some
  // unsupported word: opcode COP0 with rs == 2. Deriving this from the word
  // keeps the pin honest if the frozen bytes ever move.
  check(((kFrontierWord >> 26U) & 0x3fU) == 0x10U &&
            ((kFrontierWord >> 21U) & 0x1fU) == 2U,
        "pinned firmware frontier word is not a COP0 CFC0 encoding");

  auto root_identity = identity("threadman_frontier_root");
  const auto root = pd::plan_rooted_main_block(
      loaded, catalog, catalog.entries.front().pc, root_identity);
  check(root.succeeded(),
        "firmware threadman root block no longer plans: " + root.diagnostic);
  const auto graph =
      pd::plan_rooted_discovery_graph(loaded, catalog, root);
  check(graph.succeeded(),
        "firmware threadman root graph no longer plans: " + graph.diagnostic);

  const auto same_frontier_trace =
      [](const std::vector<pd::RootedWorklistAction>& left,
         const std::vector<pd::RootedWorklistAction>& right) {
        if (left.size() != right.size()) return false;
        for (std::size_t index = 0U; index < left.size(); ++index) {
          if (left[index].source_node_id != right[index].source_node_id ||
              left[index].candidate_pc != right[index].candidate_pc ||
              left[index].diagnostic != right[index].diagnostic) {
            return false;
          }
        }
        return true;
      };
  const auto direct = pd::run_rooted_discovery_worklist(
      loaded, catalog, graph, kPrefix, 4000U);
  const auto repeated = pd::run_rooted_discovery_worklist(
      loaded, catalog, graph, kPrefix, 4000U);
  check(direct.status == pd::RootedWorklistRunStatus::RequiresPolicy &&
            direct.graph.succeeded() &&
            direct.actions.size() == kFrontierActions &&
            direct.graph.nodes.size() == kFrontierNodes &&
            direct.diagnostic.find(
                "block instruction failed the executable canonical decode "
                "gate at 0x880011ec word 0x40456800") != std::string::npos &&
            repeated.status == direct.status &&
            repeated.actions.size() == direct.actions.size() &&
            repeated.graph.nodes.size() == direct.graph.nodes.size() &&
            same_frontier_trace(repeated.actions, direct.actions),
        "firmware threadman discovery frontier moved: actions=" +
            std::to_string(direct.actions.size()) + " nodes=" +
            std::to_string(direct.graph.nodes.size()) + " diagnostic=" +
            direct.diagnostic);

  // Sweep every catalog root, not just the first. This is the load-bearing
  // claim: across the whole module, CFC0 control index 13 is the *only*
  // instruction that blocks discovery. If any other instruction ever becomes
  // the obstruction, that is new information and this fails loudly.
  //
  // 56 of the 169 roots already reach full static completion on real
  // firmware, so the blocked roots are the actionable remainder rather than
  // the whole module. Admitting INS moved this from 48 to 49, and admitting
  // SYNC as a barrier terminal moved it from 49 to 56, which is the kind of
  // movement this count exists to make visible.
  constexpr std::size_t kCompletedRoots = 56U;
  // Roots whose own block will not plan, and roots that stop for a reason
  // other than a decode-gate rejection. The residual is now a single root,
  // 1x MFC0 from COP0 register 22 (0x4007b000), which is hardware-queued. The
  // other seven were SYNC (0x0000000f): the compiled ABI rejected them pending
  // a dedicated barrier operation, which now exists, so they complete and are
  // counted above. The 44 unplanned are unchanged and remain all CFC0.
  constexpr std::size_t kUnplannedRoots = 44U;
  constexpr std::size_t kResidualStops = 1U;
  const auto parse_gate_word =
      [](const std::string& diagnostic) -> std::optional<std::uint32_t> {
        const auto at = diagnostic.find("decode gate at ");
        if (at == std::string::npos) return std::nullopt;
        const auto word_at = diagnostic.find("word 0x", at);
        if (word_at == std::string::npos) return std::nullopt;
        const auto digits = diagnostic.substr(word_at + 7U, 8U);
        if (digits.size() != 8U) return std::nullopt;
        std::uint32_t value = 0U;
        for (const char digit : digits) {
          const auto lowered =
              static_cast<char>(std::tolower(static_cast<unsigned char>(
                  digit)));
          std::uint32_t nibble = 0U;
          if (lowered >= '0' && lowered <= '9') {
            nibble = static_cast<std::uint32_t>(lowered - '0');
          } else if (lowered >= 'a' && lowered <= 'f') {
            nibble = static_cast<std::uint32_t>(lowered - 'a') + 10U;
          } else {
            return std::nullopt;
          }
          value = (value << 4U) | nibble;
        }
        return value;
      };

  std::size_t completed = 0U;
  std::size_t gate_blocked = 0U;
  std::size_t foreign_blockers = 0U;
  std::size_t unplanned_roots = 0U;
  std::size_t residual_stops = 0U;
  std::string first_foreign;
  std::set<std::uint32_t> blocking_destinations;
  for (std::size_t index = 0U; index < catalog.entries.size(); ++index) {
    auto sweep_identity = identity("threadman_sweep_" + std::to_string(index));
    const auto sweep_root = pd::plan_rooted_main_block(
        loaded, catalog, catalog.entries[index].pc, sweep_identity);
    if (!sweep_root.succeeded()) {
      ++unplanned_roots;
      continue;
    }
    const auto sweep_graph =
        pd::plan_rooted_discovery_graph(loaded, catalog, sweep_root);
    if (!sweep_graph.succeeded()) {
      ++unplanned_roots;
      continue;
    }
    const auto sweep_run = pd::run_rooted_discovery_worklist(
        loaded, catalog, sweep_graph,
        "auto_threadman_sweep_" + std::to_string(index), 200U);
    if (sweep_run.status == pd::RootedWorklistRunStatus::Complete) {
      ++completed;
      continue;
    }
    const auto word = parse_gate_word(sweep_run.diagnostic);
    if (!word.has_value()) {
      // Stops that are not decode-gate rejections. These were previously
      // dropped without being counted, which hid a whole population; every
      // root is now accounted for so that cannot recur silently.
      ++residual_stops;
      continue;
    }
    ++gate_blocked;
    const bool is_cfc0_index_13 = ((*word >> 26U) & 0x3fU) == 0x10U &&
                                  ((*word >> 21U) & 0x1fU) == 2U &&
                                  ((*word >> 11U) & 0x1fU) == 13U &&
                                  (*word & 0x7ffU) == 0U;
    if (!is_cfc0_index_13) {
      ++foreign_blockers;
      if (first_foreign.empty()) first_foreign = sweep_run.diagnostic;
      continue;
    }
    blocking_destinations.insert((*word >> 16U) & 0x1fU);
  }
  // Every root lands in exactly one bucket. This total is asserted because
  // an earlier version of this sweep silently discarded the roots that stop
  // for a non-decode-gate reason, and that hidden population turned out to
  // contain real, actionable work.
  const auto accounted =
      completed + gate_blocked + unplanned_roots + residual_stops;
  check(completed == kCompletedRoots && gate_blocked > 0U &&
            foreign_blockers == 0U && blocking_destinations.size() > 1U &&
            unplanned_roots == kUnplannedRoots &&
            residual_stops == kResidualStops &&
            accounted == catalog.entries.size(),
        "firmware discovery root accounting changed: completed=" +
            std::to_string(completed) + " gate_blocked=" +
            std::to_string(gate_blocked) + " unplanned=" +
            std::to_string(unplanned_roots) + " residual=" +
            std::to_string(residual_stops) + " accounted=" +
            std::to_string(accounted) + " of " +
            std::to_string(catalog.entries.size()) + " foreign=" +
            std::to_string(foreign_blockers) + " destinations=" +
            std::to_string(blocking_destinations.size()) + " first_foreign=" +
            first_foreign);
}
#endif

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
  put_word(unsupported.segments[0], 0U, 0x20420001U);
  auto unsupported_catalog = pd::catalog_prx_entries(
      unsupported, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
  check(pd::plan_rooted_main_block(unsupported, unsupported_catalog, kBase,
                                   identity("unsupported"))
                .status == pd::RootedBlockPlanStatus::InvalidBlock,
        "unsupported rooted instruction was admitted");

  auto unsafe = loaded;
  put_word(unsafe.segments[0], 0U, 0x0e204010U);
  put_word(unsafe.segments[0], 1U, 0x20420001U);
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
                std::optional<std::uint8_t>(std::uint8_t{31U}) &&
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

  // A SYNC barrier terminal has a statically known successor, unlike the
  // SYSCALL and BREAK terminals whose control leaves through a guest vector.
  // Discovery must follow it, or the instructions after a SYNC would only ever
  // be found if some other edge happened to reach them.
  const auto barrier_terminal =
      plan_words(kBase, {0U, UINT32_C(0x0000000f)}, "frontier_sync_barrier");
  check(barrier_terminal.succeeded() &&
            barrier_terminal.terminal.has_value() &&
            barrier_terminal.terminal->kind == pr::CMainTerminalKind::Barrier,
        "a SYNC-terminated window did not plan as a barrier terminal");
  check(barrier_terminal.queue_candidates.size() == 1U &&
            // pc+4, not the branch terminals' pc+8: no delay slot intervenes.
            barrier_terminal.queue_candidates[0].pc == kBase + 8U &&
            barrier_terminal.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::BarrierFallthrough},
        "SYNC did not queue exactly its pc+4 fallthrough successor");
  check(barrier_terminal.unresolved_edges.empty(),
        "SYNC barrier terminal produced an unresolved edge");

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

  // The COP1 branches are terminals too: their condition lives in FCC0 at
  // execution time, but their taken target and fallthrough are static.
  const auto merged_fpu_branch = plan_words(
      kBase, {UINT32_C(0x45000001), 0U}, "frontier_bc1f_merge");
  check(merged_fpu_branch.succeeded() &&
            merged_fpu_branch.terminal.has_value() &&
            merged_fpu_branch.terminal->kind ==
                pr::CMainTerminalKind::BranchFpuFalse &&
            merged_fpu_branch.queue_candidates.size() == 1U &&
            merged_fpu_branch.queue_candidates[0].pc == kBase + 8U &&
            merged_fpu_branch.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::BranchTaken,
                    pd::RootedEdgeKind::BranchFallthrough},
        "BC1F successors were not merged deterministically");

  const auto fpu_likely_branch = plan_words(
      kBase, {0U, 0U, UINT32_C(0x4503fffe), 0U}, "frontier_bc1tl_negative");
  check(fpu_likely_branch.succeeded() &&
            fpu_likely_branch.terminal.has_value() &&
            fpu_likely_branch.terminal->kind ==
                pr::CMainTerminalKind::BranchFpuTrueLikely &&
            fpu_likely_branch.queue_candidates.size() == 2U &&
            fpu_likely_branch.queue_candidates[0].pc == kBase + 4U &&
            fpu_likely_branch.queue_candidates[0].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::LikelyBranchTaken} &&
            fpu_likely_branch.queue_candidates[1].pc == kBase + 16U &&
            fpu_likely_branch.queue_candidates[1].origins ==
                std::vector<pd::RootedEdgeKind>{
                    pd::RootedEdgeKind::LikelyBranchAnnulFallthrough},
        "BC1TL did not split its backward taken edge from its annulled "
        "fallthrough");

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
                std::optional<std::uint8_t>(std::uint8_t{7U}) &&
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
                std::optional<std::uint8_t>(std::uint8_t{7U}) &&
            jalr.unresolved_edges[0].link_register ==
                std::optional<std::uint8_t>(std::uint8_t{31U}),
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
                std::optional<std::uint8_t>(std::uint8_t{7U}) &&
            jalr_same_register.unresolved_edges[0].link_register ==
                std::optional<std::uint8_t>(std::uint8_t{7U}),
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
                "prx-child-v2:parent=sha256:", 0U) == 0U &&
            child.request.identity.edge.size() < 512U &&
            child.request.identity.edge.find(
                parent.request.identity.edge) == std::string::npos &&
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
                "prx-child-v2:", 0U) == 0U,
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
                "prx-alias-group-v2:", 0U) == 0U &&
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
                "prx-alias-entry-v2:", 0U) == 0U &&
            alias_group.entries[1].candidate.pc == 0x08804104U &&
            alias_group.entries[1].word_offset == 1U &&
            alias_group.entries[1].identity.symbol_stem ==
                "cpu_branch_alias_entry" &&
            alias_group.entries[1].identity.edge.rfind(
                "prx-alias-entry-v2:", 0U) == 0U &&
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

  const auto graph_root =
      pd::plan_rooted_discovery_graph(loaded, catalog, planned);
  check(graph_root.succeeded() && graph_root.nodes.empty() &&
            graph_root.root.request.words == planned.request.words,
        "graph-wide discovery did not retain the authoritative root");
  const auto automatic_root_step =
      pd::advance_rooted_discovery_worklist(
          loaded, catalog, graph_root, "auto_cpu_branch");
  check(automatic_root_step.advanced() &&
            automatic_root_step.source_node_id == 0U &&
            automatic_root_step.candidate_pc ==
                std::optional<std::uint32_t>(0x088040d0U) &&
            automatic_root_step.graph.nodes.size() == 1U &&
            std::get<pd::RootedChildBlockPlan>(
                automatic_root_step.graph.nodes[0].plan)
                    .request.base_pc == 0x088040d0U,
        "rooted worklist did not append its deterministic first child: " +
            automatic_root_step.diagnostic);
  const auto invalid_worklist_prefix =
      pd::advance_rooted_discovery_worklist(
          loaded, catalog, graph_root, "Invalid-Prefix");
  check(invalid_worklist_prefix.status ==
                pd::RootedWorklistAdvanceStatus::InvalidRequest &&
            invalid_worklist_prefix.graph.nodes.empty(),
        "rooted worklist accepted a noncanonical symbol prefix");
  const auto invalid_worklist_run_prefix =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, graph_root, "Invalid-Prefix", 1U);
  check(invalid_worklist_run_prefix.status ==
                pd::RootedWorklistRunStatus::InvalidRequest &&
            invalid_worklist_run_prefix.graph.nodes.empty() &&
            invalid_worklist_run_prefix.actions.empty(),
        "bounded rooted worklist accepted a noncanonical symbol prefix");
  const auto graph_fallthrough_sibling =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_root, 0U, *fallthrough,
          "graph_global_symbol");
  check(graph_fallthrough_sibling.succeeded(),
        "graph-wide sibling setup did not append the fallthrough child");
  const auto duplicate_global_symbol =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_fallthrough_sibling, 0U, *taken,
          "graph_global_symbol");
  check(duplicate_global_symbol.status ==
                pd::RootedDiscoveryGraphStatus::InvalidRequest &&
            duplicate_global_symbol.root.request.words.empty() &&
            duplicate_global_symbol.nodes.empty(),
        "graph-wide discovery permitted a sibling symbol collision");
  auto stale_graph_candidate = *taken;
  stale_graph_candidate.source_terminal_pc ^= 4U;
  const auto stale_graph_candidate_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_root, 0U, stale_graph_candidate,
          "graph_stale_candidate");
  check(stale_graph_candidate_rejected.status ==
                pd::RootedDiscoveryGraphStatus::InvalidCandidate &&
            stale_graph_candidate_rejected.nodes.empty(),
        "graph-wide discovery accepted mutated parent-edge evidence");
  const auto graph_taken =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_root, 0U, *taken,
          "graph_cpu_branch_taken");
  check(graph_taken.succeeded() && graph_taken.nodes.size() == 1U &&
            graph_taken.nodes[0].parent_node_id == 0U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_taken.nodes[0].plan)
                    .request.base_pc == 0x088040f0U,
        "graph-wide discovery did not append the real taken child");
  const auto graph_taken_with_root_fallthrough =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_taken, 0U, *fallthrough,
          "graph_cpu_branch_automatic_root_fallthrough");
  check(graph_taken_with_root_fallthrough.succeeded(),
        "automatic alias-group setup lost the root fallthrough");
  const auto automatic_alias_step =
      pd::advance_rooted_discovery_worklist(
          loaded, catalog, graph_taken_with_root_fallthrough,
          "auto_cpu_branch");
  check(automatic_alias_step.advanced() &&
            automatic_alias_step.source_node_id == 1U &&
            automatic_alias_step.candidate_pc ==
                std::optional<std::uint32_t>(0x08804100U) &&
            automatic_alias_step.graph.nodes.size() == 3U &&
            std::holds_alternative<pd::RootedAliasGroupPlan>(
                automatic_alias_step.graph.nodes[2].plan),
        "rooted worklist did not classify the first suffix-sharing "
        "frontier: " +
            automatic_alias_step.diagnostic);
  const auto graph_alias =
      pd::append_rooted_discovery_alias_group(
          loaded, catalog, graph_taken, 1U,
          "graph_cpu_branch_alias_group",
          {{0x08804104U, "graph_cpu_branch_alias_entry"},
           {0x08804100U, "graph_cpu_branch_alias_host"}});
  check(graph_alias.succeeded() && graph_alias.nodes.size() == 2U &&
            graph_alias.nodes[1].parent_node_id == 1U &&
            std::get<pd::RootedAliasGroupPlan>(
                graph_alias.nodes[1].plan)
                    .shared_request.base_pc == 0x08804100U,
        "graph-wide discovery did not append the first alias group");
  const auto graph_nested_alias =
      pd::append_rooted_discovery_alias_group(
          loaded, catalog, graph_alias, 2U,
          "graph_cpu_branch_nested_alias_group",
          {{0x08804118U, "graph_cpu_branch_nested_alias_entry"},
           {0x08804114U, "graph_cpu_branch_nested_alias_host"}});
  check(graph_nested_alias.succeeded() &&
            graph_nested_alias.nodes.size() == 3U &&
            graph_nested_alias.nodes[2].parent_node_id == 2U &&
            std::get<pd::RootedAliasGroupPlan>(
                graph_nested_alias.nodes[2].plan)
                    .shared_request.words ==
                expected_nested_alias_host,
        "graph-wide discovery did not replay through the nested group");

  const auto graph_sll_alias =
      pd::append_rooted_discovery_alias_group(
          loaded, catalog, graph_nested_alias, 3U,
          "graph_cpu_branch_sll_alias_group",
          {{0x08804130U, "graph_cpu_branch_sll_alias_entry"},
           {0x08804128U, "graph_cpu_branch_sll_alias_host"}});
  const std::vector<std::uint32_t> expected_sll_alias_host{
      0x8c620000U, 0x00023a80U, 0x3c040000U,
      0x24820000U, 0x5040000cU, 0x3c020882U};
  check(graph_sll_alias.succeeded() &&
            graph_sll_alias.nodes.size() == 4U &&
            graph_sll_alias.nodes[3].parent_node_id == 3U,
        "graph-wide discovery did not append the SLL alias cohort: " +
            graph_sll_alias.diagnostic);
  const auto& sll_alias =
      std::get<pd::RootedAliasGroupPlan>(
          graph_sll_alias.nodes[3].plan);
  check(sll_alias.shared_request.base_pc == 0x08804128U &&
            sll_alias.shared_request.words ==
                expected_sll_alias_host &&
            sll_alias.entries.size() == 2U &&
            sll_alias.entries[0].candidate.pc == 0x08804128U &&
            sll_alias.entries[0].word_offset == 0U &&
            sll_alias.entries[1].candidate.pc == 0x08804130U &&
            sll_alias.entries[1].word_offset == 2U &&
            sll_alias.terminal.has_value() &&
            sll_alias.terminal->kind ==
                pr::CMainTerminalKind::BranchEqualLikely &&
            sll_alias.terminal->terminal_pc == 0x08804138U &&
            sll_alias.terminal->delay_pc == 0x0880413cU &&
            sll_alias.queue_candidates.size() == 2U &&
            sll_alias.queue_candidates[0].pc == 0x08804140U &&
            sll_alias.queue_candidates[1].pc == 0x0880416cU,
        "real SLL alias cohort lost its host, suffix, or BEQL frontier");
  const auto emitted_sll_alias =
      pr::emit_main_block_c(sll_alias.shared_request);
  check(emitted_sll_alias.succeeded() &&
            emitted_sll_alias.source.find(
                "psprecomp_compiled_read_gpr(runtime, 2U, &left, exit)") !=
                std::string::npos &&
            emitted_sll_alias.source.find(
                "runtime, 7U, left << 10U, exit") !=
                std::string::npos,
        "real graph-discovered SLL host did not lower the decoded shift");

  const auto call_host_candidate = std::find_if(
      sll_alias.queue_candidates.begin(),
      sll_alias.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x08804140U;
      });
  const auto backedge_candidate = std::find_if(
      sll_alias.queue_candidates.begin(),
      sll_alias.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x0880416cU;
      });
  check(call_host_candidate != sll_alias.queue_candidates.end() &&
            backedge_candidate != sll_alias.queue_candidates.end(),
        "SLL alias frontier candidates disappeared");
  const auto graph_call_host =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_sll_alias, 4U,
          *call_host_candidate, "graph_cpu_branch_call_host");
  const std::vector<std::uint32_t> expected_call_host{
      0x8c840000U, 0x3c050880U, 0x24a54000U,
      0x0e206df2U, 0x00004821U};
  check(graph_call_host.succeeded() &&
            graph_call_host.nodes.size() == 5U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_call_host.nodes[4].plan)
                    .request.words == expected_call_host,
        "graph-wide discovery did not append the 0x08804140 call host: " +
            graph_call_host.diagnostic);

  const auto cross_sibling_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_call_host, 4U,
          *backedge_candidate, "graph_cpu_branch_backedge");
  check(cross_sibling_rejected.status ==
                pd::RootedDiscoveryGraphStatus::OwnershipConflict &&
            cross_sibling_rejected.root.request.words.empty() &&
            cross_sibling_rejected.nodes.empty() &&
            cross_sibling_rejected.diagnostic.find(
                "undeclared interior") != std::string::npos,
        "graph-wide discovery accepted a new frontier into 0x08804144");
  const auto cross_sibling_resolved =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_call_host, 4U,
          *backedge_candidate, "graph_cpu_branch_backedge",
          {{5U, 0x08804144U,
            "graph_cpu_branch_call_host_interior"}});
  check(cross_sibling_resolved.succeeded() &&
            cross_sibling_resolved.nodes.size() == 6U &&
            cross_sibling_resolved.existing_aliases.size() == 1U,
        "atomic existing-host alias transaction did not resolve "
        "0x08804144: " +
            cross_sibling_resolved.diagnostic);
  const auto& resolved_alias =
      cross_sibling_resolved.existing_aliases[0];
  check(resolved_alias.source_node_id == 6U &&
            resolved_alias.owner_node_id == 5U &&
            resolved_alias.candidate.pc == 0x08804144U &&
            resolved_alias.word_offset == 1U &&
            resolved_alias.identity.symbol_stem ==
                "graph_cpu_branch_call_host_interior" &&
            resolved_alias.identity.edge.rfind(
                "prx-existing-alias-v2:", 0U) == 0U &&
            std::get<pd::RootedChildBlockPlan>(
                cross_sibling_resolved.nodes[4].plan)
                    .request.words == expected_call_host,
        "existing-host alias changed owner bytes or lost wrapper evidence");
  const auto& resolved_call_host =
      std::get<pd::RootedChildBlockPlan>(
          cross_sibling_resolved.nodes[4].plan);
  const auto call_continuation_candidate = std::find_if(
      resolved_call_host.queue_candidates.begin(),
      resolved_call_host.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x08804154U;
      });
  const auto first_call_target_candidate = std::find_if(
      resolved_call_host.queue_candidates.begin(),
      resolved_call_host.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x0881b7c8U;
      });
  check(call_continuation_candidate !=
                resolved_call_host.queue_candidates.end() &&
            first_call_target_candidate !=
                resolved_call_host.queue_candidates.end(),
        "resolved call host lost its continuation or call target");
  const auto graph_call_continuation =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, cross_sibling_resolved, 5U,
          *call_continuation_candidate,
          "graph_cpu_branch_call_continuation");
  const std::vector<std::uint32_t> expected_call_continuation{
      0x00402021U, 0x02002821U, 0x0e206df4U, 0x02203021U};
  check(graph_call_continuation.succeeded() &&
            graph_call_continuation.nodes.size() == 7U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_call_continuation.nodes[6].plan)
                    .request.words == expected_call_continuation,
        "graph did not append the second output-call continuation");
  const auto graph_first_call_target =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_call_continuation, 5U,
          *first_call_target_candidate,
          "graph_cpu_branch_first_call_target");
  const std::vector<std::uint32_t> expected_first_call_target{
      0x03e00008U, 0x00000000U};
  check(graph_first_call_target.succeeded() &&
            graph_first_call_target.nodes.size() == 8U,
        "graph did not append the first output-call target");
  const auto& first_call_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_first_call_target.nodes[7].plan);
  check(first_call_target.request.words ==
                expected_first_call_target &&
            first_call_target.queue_candidates.empty() &&
            first_call_target.unresolved_edges.size() == 1U &&
            first_call_target.unresolved_edges[0].kind ==
                pd::RootedEdgeKind::IndirectJumpTarget &&
            first_call_target.unresolved_edges[0].target_register ==
                std::optional<std::uint8_t>(std::uint8_t{31U}),
        "first output-call JR target lost its dynamic return edge");
  const auto& second_call_host =
      std::get<pd::RootedChildBlockPlan>(
          graph_first_call_target.nodes[6].plan);
  const auto second_call_continuation_candidate = std::find_if(
      second_call_host.queue_candidates.begin(),
      second_call_host.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x08804164U;
      });
  const auto second_call_target_candidate = std::find_if(
      second_call_host.queue_candidates.begin(),
      second_call_host.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x0881b7d0U;
      });
  check(second_call_continuation_candidate !=
                second_call_host.queue_candidates.end() &&
            second_call_target_candidate !=
                second_call_host.queue_candidates.end(),
        "second call host lost its continuation or target");
  const auto graph_with_root_fallthrough =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_first_call_target, 0U,
          *fallthrough, "graph_cpu_branch_root_fallthrough");
  check(graph_with_root_fallthrough.succeeded() &&
            graph_with_root_fallthrough.nodes.size() == 9U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_with_root_fallthrough.nodes[8].plan)
                    .request.words == fallthrough_child.request.words,
        "graph did not append the deferred root fallthrough host");
  const auto& graph_root_fallthrough =
      std::get<pd::RootedChildBlockPlan>(
          graph_with_root_fallthrough.nodes[8].plan);
  const auto root_call_target_candidate = std::find_if(
      graph_root_fallthrough.queue_candidates.begin(),
      graph_root_fallthrough.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x08804000U;
      });
  const auto root_return_host_candidate = std::find_if(
      graph_root_fallthrough.queue_candidates.begin(),
      graph_root_fallthrough.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x088040d8U;
      });
  check(root_call_target_candidate !=
                graph_root_fallthrough.queue_candidates.end() &&
            root_return_host_candidate !=
                graph_root_fallthrough.queue_candidates.end(),
        "deferred root fallthrough lost its target or continuation");
  const auto graph_root_call_target =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_with_root_fallthrough, 9U,
          *root_call_target_candidate,
          "graph_cpu_branch_root_call_target");
  const std::vector<std::uint32_t> expected_root_call_target{
      0x27bdff90U, 0xafb50068U, 0xafb40064U,
      0xafb30060U, 0xafb2005cU, 0xafb10058U,
      0xafb00054U, 0xafbf006cU, 0x0080a021U,
      0x00a09821U, 0x0e206d6aU, 0x00009021U};
  check(graph_root_call_target.succeeded() &&
            graph_root_call_target.nodes.size() == 10U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_root_call_target.nodes[9].plan)
                    .request.words == expected_root_call_target,
        "graph did not append the root call target");
  const auto graph_root_return_host =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_root_call_target, 9U,
          *root_return_host_candidate,
          "graph_cpu_branch_root_return_host");
  const std::vector<std::uint32_t> expected_root_return_host{
      0x24020001U, 0x8fbf000cU, 0x8fb10008U,
      0x8fb00004U, 0x03e00008U, 0x27bd0010U};
  check(graph_root_return_host.succeeded() &&
            graph_root_return_host.nodes.size() == 11U,
        "graph did not append the root return host");
  const auto& root_return_host =
      std::get<pd::RootedChildBlockPlan>(
          graph_root_return_host.nodes[10].plan);
  check(root_return_host.request.base_pc == 0x088040d8U &&
            root_return_host.request.words ==
                expected_root_return_host &&
            root_return_host.queue_candidates.empty() &&
            root_return_host.unresolved_edges.size() == 1U &&
            root_return_host.unresolved_edges[0].kind ==
                pd::RootedEdgeKind::IndirectJumpTarget &&
            root_return_host.unresolved_edges[0].target_register ==
                std::optional<std::uint8_t>(std::uint8_t{31U}),
        "root return host lost its value, restores, or JR edge");

  const auto graph_second_call_continuation =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_root_return_host, 7U,
          *second_call_continuation_candidate,
          "graph_cpu_branch_second_call_continuation",
          {{11U, 0x088040dcU,
            "graph_cpu_branch_root_return_entry"}});
  const std::vector<std::uint32_t>
      expected_second_call_continuation{
          0x0a201037U, 0x00001021U};
  check(graph_second_call_continuation.succeeded() &&
            graph_second_call_continuation.nodes.size() == 12U &&
            graph_second_call_continuation.existing_aliases.size() ==
                2U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_second_call_continuation.nodes[11].plan)
                    .request.words ==
                expected_second_call_continuation,
        "graph did not append the 0x08804164 continuation: " +
            graph_second_call_continuation.diagnostic);
  const auto& root_return_alias =
      graph_second_call_continuation.existing_aliases[1];
  check(root_return_alias.source_node_id == 12U &&
            root_return_alias.owner_node_id == 11U &&
            root_return_alias.candidate.pc == 0x088040dcU &&
            root_return_alias.word_offset == 1U &&
            root_return_alias.identity.symbol_stem ==
                "graph_cpu_branch_root_return_entry",
        "root return suffix did not retain its exact alias wrapper");
  const auto graph_second_call_target =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_second_call_continuation, 7U,
          *second_call_target_candidate,
          "graph_cpu_branch_second_call_target");
  check(graph_second_call_target.succeeded() &&
            graph_second_call_target.nodes.size() == 13U,
        "graph did not append the second output-call target");
  const auto& second_call_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_second_call_target.nodes[12].plan);
  check(second_call_target.request.words ==
                expected_first_call_target &&
            second_call_target.queue_candidates.empty() &&
            second_call_target.unresolved_edges.size() == 1U &&
            second_call_target.unresolved_edges[0].kind ==
                pd::RootedEdgeKind::IndirectJumpTarget,
        "second output-call target lost its exact JR return");
  const auto& second_call_continuation =
      std::get<pd::RootedChildBlockPlan>(
          graph_second_call_target.nodes[11].plan);
  check(second_call_continuation.queue_candidates.size() == 1U &&
            second_call_continuation.queue_candidates[0].pc ==
                0x088040dcU,
        "second output-call continuation lost its return target");
  const auto& root_call_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_second_call_target.nodes[9].plan);
  const auto root_linear_candidate = std::find_if(
      root_call_target.queue_candidates.begin(),
      root_call_target.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x08804030U;
      });
  const auto root_helper_candidate = std::find_if(
      root_call_target.queue_candidates.begin(),
      root_call_target.queue_candidates.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x0881b5a8U;
      });
  check(root_linear_candidate !=
                root_call_target.queue_candidates.end() &&
            root_helper_candidate !=
                root_call_target.queue_candidates.end(),
        "root call target lost its continuation or helper");
  const auto graph_root_linear =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_second_call_target, 10U,
          *root_linear_candidate, "graph_cpu_branch_root_linear");
  const std::vector<std::uint32_t> expected_root_linear{
      0x03a08821U, 0x00008021U, 0x0a201011U, 0x24150013U};
  check(graph_root_linear.succeeded() &&
            graph_root_linear.nodes.size() == 14U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_root_linear.nodes[13].plan)
                    .request.words == expected_root_linear,
        "graph did not append the root linear continuation");
  const auto graph_root_helper =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_root_linear, 10U,
          *root_helper_candidate, "graph_cpu_branch_root_helper");
  const std::vector<std::uint32_t> expected_root_helper{
      0x27bdffe0U, 0xafbf0014U, 0x0e201091U, 0x00000000U};
  check(graph_root_helper.succeeded() &&
            graph_root_helper.nodes.size() == 15U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_root_helper.nodes[14].plan)
                    .request.words == expected_root_helper,
        "graph did not append the root helper target");
  const auto& root_linear =
      std::get<pd::RootedChildBlockPlan>(
          graph_root_helper.nodes[13].plan);
  check(root_linear.queue_candidates.size() == 1U &&
            root_linear.queue_candidates[0].pc == 0x08804044U,
        "root linear block lost its 0x08804044 target");
  const auto graph_root_sltu =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_root_helper, 14U,
          root_linear.queue_candidates[0],
          "graph_cpu_branch_root_sltu");
  const std::vector<std::uint32_t> expected_root_sltu{
      0x0214102bU, 0x10400007U, 0x02702021U};
  check(graph_root_sltu.succeeded() &&
            graph_root_sltu.nodes.size() == 16U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_root_sltu.nodes[15].plan)
                    .request.words == expected_root_sltu,
        "graph did not append the real SLTU branch");

  const auto& root_helper =
      std::get<pd::RootedChildBlockPlan>(
          graph_root_sltu.nodes[14].plan);
  check(root_helper.queue_candidates.size() == 2U,
        "root helper lost its two-candidate frontier");
  const auto& sltu_branch =
      std::get<pd::RootedChildBlockPlan>(
          graph_root_sltu.nodes[15].plan);
  check(sltu_branch.queue_candidates.size() == 2U,
        "SLTU branch lost its two-candidate frontier");
  const auto candidate_at =
      [](const std::vector<pd::RootedQueueCandidate>& candidates,
         const std::uint32_t pc)
      -> const pd::RootedQueueCandidate& {
    const auto found = std::find_if(
        candidates.begin(), candidates.end(),
        [pc](const pd::RootedQueueCandidate& candidate) {
          return candidate.pc == pc;
        });
    check(found != candidates.end(),
          "graph frontier lost expected candidate " +
              std::to_string(pc));
    return *found;
  };
  const auto append_exact_child =
      [&](const pd::RootedDiscoveryGraphPlan& graph,
          const std::uint32_t parent_node_id,
          const pd::RootedQueueCandidate& candidate,
          const std::string& symbol,
          const std::vector<std::uint32_t>& expected_words) {
    const auto next = pd::append_rooted_discovery_child_block(
        loaded, catalog, graph, parent_node_id, candidate, symbol);
    check(next.succeeded() &&
              next.nodes.size() == graph.nodes.size() + 1U &&
              std::get<pd::RootedChildBlockPlan>(
                  next.nodes.back().plan)
                      .request.words == expected_words,
          symbol + " did not append its exact graph block: " +
              next.diagnostic);
    return next;
  };

  const auto graph_sltu_fallthrough =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_root_sltu, 16U,
          candidate_at(sltu_branch.queue_candidates, 0x08804050U),
          "graph_cpu_branch_sltu_fallthrough");
  const std::vector<std::uint32_t> expected_sltu_fallthrough{
      0xae240000U, 0x26520001U, 0x0e20225bU, 0x26310004U};
  check(graph_sltu_fallthrough.succeeded() &&
            std::get<pd::RootedChildBlockPlan>(
                graph_sltu_fallthrough.nodes[16].plan)
                    .request.words == expected_sltu_fallthrough,
        "graph lost the SLTU fallthrough call block");
  const auto graph_sltu_taken =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_sltu_fallthrough, 16U,
          candidate_at(sltu_branch.queue_candidates, 0x08804068U),
          "graph_cpu_branch_sltu_taken");
  const std::vector<std::uint32_t> expected_sltu_taken{
      0x00121080U, 0x03a21821U, 0x3c020881U,
      0x2442b1d0U, 0x10400004U, 0xac600000U};
  check(graph_sltu_taken.succeeded() &&
            std::get<pd::RootedChildBlockPlan>(
                graph_sltu_taken.nodes[17].plan)
                    .request.words == expected_sltu_taken,
        "graph lost the SLTU taken SW-delay block");
  const auto graph_helper_body =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_sltu_taken, 15U,
          candidate_at(root_helper.queue_candidates, 0x08804244U),
          "graph_cpu_branch_helper_body");
  const std::vector<std::uint32_t> expected_helper_body{
      0x3c020000U, 0x27bdfff8U, 0x24420000U,
      0x10400006U, 0xafbf0004U};
  check(graph_helper_body.succeeded() &&
            std::get<pd::RootedChildBlockPlan>(
                graph_helper_body.nodes[18].plan)
                    .request.words == expected_helper_body,
        "graph lost the helper SW-delay branch");
  const auto graph_helper_continuation =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_helper_body, 15U,
          candidate_at(root_helper.queue_candidates, 0x0881b5b8U),
          "graph_cpu_branch_helper_continuation");
  const std::vector<std::uint32_t> expected_helper_continuation{
      0x0e206d51U, 0x00000000U};
  check(graph_helper_continuation.succeeded() &&
            graph_helper_continuation.nodes.size() == 20U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_helper_continuation.nodes[19].plan)
                    .request.words == expected_helper_continuation,
        "graph lost the helper continuation call");
  const auto& sltu_fallthrough =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_continuation.nodes[16].plan);
  const auto& sltu_taken =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_continuation.nodes[17].plan);
  const auto& helper_body =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_continuation.nodes[18].plan);
  const auto& helper_continuation =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_continuation.nodes[19].plan);

  const auto graph_loop_back = append_exact_child(
      graph_helper_continuation, 17U,
      candidate_at(sltu_fallthrough.queue_candidates, 0x08804060U),
      "graph_cpu_branch_loop_back",
      {0x1655fff7U, 0x24420001U});
  const auto graph_loop_back_expanded =
      pd::expand_rooted_discovery_owner_backward(
          loaded, catalog, graph_loop_back, 21U, 0x08804040U,
          16U, "graph_cpu_branch_root_sltu_expanded_host");
  check(graph_loop_back_expanded.succeeded() &&
            graph_loop_back_expanded.nodes.size() == 21U &&
            graph_loop_back_expanded.owner_expansions.size() == 1U,
        "0x08804040 did not expand the existing SLTU owner: " +
            graph_loop_back_expanded.diagnostic);
  const auto& sltu_expansion =
      graph_loop_back_expanded.owner_expansions[0];
  check(sltu_expansion.source_node_id == 21U &&
            sltu_expansion.owner_node_id == 16U &&
            sltu_expansion.owner_word_offset == 1U &&
            sltu_expansion.shared_plan.request.words ==
                std::vector<std::uint32_t>{
                    0x00508021U, 0x0214102bU,
                    0x10400007U, 0x02702021U},
        "SLTU owner expansion lost its exact prefix or suffix offset");
  auto stale_loop_back_expansion = graph_loop_back_expanded;
  stale_loop_back_expansion.owner_expansions[0].owner_word_offset = 2U;
  const auto stale_loop_back_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, stale_loop_back_expansion, 17U,
          candidate_at(sltu_fallthrough.queue_candidates, 0x0880896cU),
          "graph_cpu_branch_stale_expansion_probe");
  check(stale_loop_back_rejected.status ==
                pd::RootedDiscoveryGraphStatus::InvalidGraph &&
            stale_loop_back_rejected.nodes.empty() &&
            stale_loop_back_rejected.owner_expansions.empty(),
        "mutated owner-expansion evidence survived replay");
  const auto loop_scan_candidate =
      candidate_at(sltu_fallthrough.queue_candidates, 0x0880896cU);
  const auto loop_scan_without_alias =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_loop_back_expanded, 17U,
          loop_scan_candidate, "graph_cpu_branch_loop_scan_plain");
  check(loop_scan_without_alias.status ==
                pd::RootedDiscoveryGraphStatus::OwnershipConflict &&
            loop_scan_without_alias.diagnostic.find(
                "undeclared interior") != std::string::npos,
        "self-interior branch target was admitted without a wrapper");
  const auto graph_loop_scan =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_loop_back_expanded, 17U,
          loop_scan_candidate, "graph_cpu_branch_loop_scan",
          {{22U, 0x08808970U,
            "graph_cpu_branch_loop_scan_body"}});
  const std::vector<std::uint32_t> expected_loop_scan{
      0x24820001U, 0x90830000U, 0x1460fffeU, 0x24840001U};
  check(graph_loop_scan.succeeded() &&
            graph_loop_scan.nodes.size() == 22U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_loop_scan.nodes[21].plan)
                    .request.words == expected_loop_scan &&
            graph_loop_scan.existing_aliases.size() == 3U,
        "graph did not append the LBU loop with its self alias: " +
            graph_loop_scan.diagnostic);
  const auto& loop_scan_alias =
      graph_loop_scan.existing_aliases[2];
  check(loop_scan_alias.source_node_id == 22U &&
            loop_scan_alias.owner_node_id == 22U &&
            loop_scan_alias.candidate.pc == 0x08808970U &&
            loop_scan_alias.word_offset == 1U,
        "self-interior LBU loop alias lost its exact offset");

  const auto graph_taken_fallthrough = append_exact_child(
      graph_loop_scan, 18U,
      candidate_at(sltu_taken.queue_candidates, 0x08804080U),
      "graph_cpu_branch_taken_fallthrough",
      {0x02402021U, 0x0e202c74U, 0x03a02821U});
  const auto graph_taken_output = append_exact_child(
      graph_taken_fallthrough, 18U,
      candidate_at(sltu_taken.queue_candidates, 0x0880408cU),
      "graph_cpu_branch_taken_output",
      {0x3c040882U, 0x0e201563U, 0x2484b5ccU});
  const auto graph_helper_fallthrough = append_exact_child(
      graph_taken_output, 19U,
      candidate_at(helper_body.queue_candidates, 0x08804258U),
      "graph_cpu_branch_helper_fallthrough",
      {0x3c040882U, 0x3c050882U, 0x2484c9b8U,
       0x0c000000U, 0x24a5dee8U});
  const auto graph_helper_taken = append_exact_child(
      graph_helper_fallthrough, 19U,
      candidate_at(helper_body.queue_candidates, 0x0880426cU),
      "graph_cpu_branch_helper_taken",
      {0x3c040882U, 0x8c82cb04U, 0x10400007U, 0x3c020000U});
  const auto graph_helper_call_target = append_exact_child(
      graph_helper_taken, 20U,
      candidate_at(helper_continuation.queue_candidates, 0x0881b544U),
      "graph_cpu_branch_helper_call_target",
      {0x3c020882U, 0x8c44caf4U, 0x27bdfff0U, 0x2403ffffU,
       0xafbf000cU, 0xafb10008U, 0x10830008U, 0xafb00004U});
  const auto graph_helper_return = append_exact_child(
      graph_helper_call_target, 20U,
      candidate_at(helper_continuation.queue_candidates, 0x0881b5c0U),
      "graph_cpu_branch_helper_return",
      {0x8fbf0014U, 0x03e00008U, 0x27bd0020U});
  check(graph_helper_return.nodes.size() == 28U,
        "deep graph frontier did not retain all appended nodes");
  const auto convergence_smoke =
      pd::resolve_rooted_discovery_existing_entries(
          loaded, catalog, graph_helper_return,
          {{23U, 24U, 0x0880408cU}});
  check(convergence_smoke.succeeded() &&
            convergence_smoke.existing_entry_resolutions.size() == 1U,
        "small exact-entry convergence did not resolve atomically: " +
            convergence_smoke.diagnostic);
  auto stale_convergence = convergence_smoke;
  stale_convergence.existing_entry_resolutions[0].owner_node_id = 25U;
  const auto stale_convergence_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, stale_convergence, 22U,
          candidate_at(
              std::get<pd::RootedChildBlockPlan>(
                  graph_helper_return.nodes[21].plan)
                  .queue_candidates,
              0x0880897cU),
          "graph_cpu_branch_stale_convergence_probe");
  check(stale_convergence_rejected.status ==
                pd::RootedDiscoveryGraphStatus::InvalidGraph &&
            stale_convergence_rejected.nodes.empty() &&
            stale_convergence_rejected
                .existing_entry_resolutions.empty(),
        "mutated exact-entry convergence survived replay");
  const auto& convergence_source =
      std::get<pd::RootedChildBlockPlan>(
          convergence_smoke.nodes[22].plan);
  const auto convergence_reused =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, convergence_smoke, 23U,
          candidate_at(convergence_source.queue_candidates,
                       0x0880408cU),
          "graph_cpu_branch_small_reused_convergence");
  check(convergence_reused.status ==
                pd::RootedDiscoveryGraphStatus::InvalidCandidate &&
            convergence_reused.nodes.empty() &&
            convergence_reused.existing_entry_resolutions.empty(),
        "small exact-entry convergence did not consume its source edge");
  const auto& loop_back =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_return.nodes[20].plan);
  const auto host_expansion_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_helper_return, 21U,
          candidate_at(loop_back.queue_candidates, 0x08804040U),
          "graph_cpu_branch_host_expansion_plain");
  check(host_expansion_rejected.status ==
                pd::RootedDiscoveryGraphStatus::InvalidCandidate,
        "resolved 0x08804040 expansion edge was admitted twice");
  const auto existing_sltu_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_helper_return, 21U,
          candidate_at(loop_back.queue_candidates, 0x08804068U),
          "graph_cpu_branch_existing_sltu");
  check(existing_sltu_rejected.status ==
                pd::RootedDiscoveryGraphStatus::OwnershipConflict,
        "exact existing 0x08804068 entry was re-owned");

  const auto& loop_scan =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_return.nodes[21].plan);
  const auto graph_loop_return = append_exact_child(
      graph_helper_return, 22U,
      candidate_at(loop_scan.queue_candidates, 0x0880897cU),
      "graph_cpu_branch_loop_return",
      {0x03e00008U, 0x00821023U});
  const auto& taken_fallthrough =
      std::get<pd::RootedChildBlockPlan>(
          graph_loop_return.nodes[22].plan);
  const auto graph_taken_helper = append_exact_child(
      graph_loop_return, 23U,
      candidate_at(taken_fallthrough.queue_candidates, 0x0880b1d0U),
      "graph_cpu_branch_taken_helper",
      {0x8ca40000U, 0x27bdfff8U, 0xafbf0004U,
       0x0e204ee8U, 0x00000000U});
  const auto& taken_output =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper.nodes[23].plan);
  const auto graph_taken_output_continuation = append_exact_child(
      graph_taken_helper, 24U,
      candidate_at(taken_output.queue_candidates, 0x08804098U),
      "graph_cpu_branch_taken_output_continuation",
      {0x02402021U, 0x0e20150eU, 0x03a02821U});
  const auto graph_taken_output_target = append_exact_child(
      graph_taken_output_continuation, 24U,
      candidate_at(taken_output.queue_candidates, 0x0880558cU),
      "graph_cpu_branch_taken_output_target",
      {0x00802821U, 0x00003021U, 0x00002021U,
       0x0a202f1aU, 0x00003821U});
  const auto& helper_taken =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_output_target.nodes[25].plan);
  const auto graph_helper_return_branch = append_exact_child(
      graph_taken_output_target, 26U,
      candidate_at(helper_taken.queue_candidates, 0x0880427cU),
      "graph_cpu_branch_helper_return_branch",
      {0x24590000U, 0x13200004U, 0x8fbf0004U});
  const auto graph_helper_direct_return = append_exact_child(
      graph_helper_return_branch, 26U,
      candidate_at(helper_taken.queue_candidates, 0x08804294U),
      "graph_cpu_branch_helper_direct_return",
      {0x8fbf0004U, 0x03e00008U, 0x27bd0008U});
  const auto& helper_call_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_direct_return.nodes[26].plan);
  const auto graph_helper_indirect = append_exact_child(
      graph_helper_direct_return, 27U,
      candidate_at(helper_call_target.queue_candidates, 0x0881b564U),
      "graph_cpu_branch_helper_indirect",
      {0x2450caf4U, 0x2411ffffU, 0x0080f809U, 0x2610fffcU});
  const auto graph_helper_epilogue = append_exact_child(
      graph_helper_indirect, 27U,
      candidate_at(helper_call_target.queue_candidates, 0x0881b580U),
      "graph_cpu_branch_helper_epilogue",
      {0x8fbf000cU, 0x8fb10008U, 0x8fb00004U,
       0x03e00008U, 0x27bd0010U});
  check(graph_helper_epilogue.nodes.size() == 36U,
        "far graph frontier did not retain all exact children");

  const auto& taken_helper =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_epilogue.nodes[29].plan);
  const auto graph_taken_helper_continuation = append_exact_child(
      graph_helper_epilogue, 30U,
      candidate_at(taken_helper.queue_candidates, 0x0880b1e4U),
      "graph_cpu_branch_taken_helper_continuation",
      {0x8fbf0004U, 0x0a202e7dU, 0x27bd0008U});
  const auto graph_taken_helper_target = append_exact_child(
      graph_taken_helper_continuation, 30U,
      candidate_at(taken_helper.queue_candidates, 0x08813ba0U),
      "graph_cpu_branch_taken_helper_target",
      {0x27bdfbf0U, 0x1080000eU, 0xafbf040cU});

  const auto& taken_output_continuation =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_target.nodes[30].plan);
  const auto graph_output_continuation_return = append_exact_child(
      graph_taken_helper_target, 31U,
      candidate_at(taken_output_continuation.queue_candidates,
                   0x088040a4U),
      "graph_cpu_branch_output_continuation_return",
      {0x0e201568U, 0x00402021U});
  const auto graph_output_continuation_target = append_exact_child(
      graph_output_continuation_return, 31U,
      candidate_at(taken_output_continuation.queue_candidates,
                   0x08805438U),
      "graph_cpu_branch_output_continuation_target",
      {0x27bdffe0U, 0xafbf001cU, 0xafbe0018U, 0x03a0f021U,
       0xafc40008U, 0xafc5000cU, 0xafc00000U, 0x3c020882U,
       0x2444bd10U, 0x24050003U, 0x00003021U, 0x00003821U,
       0x00004021U, 0x00004821U, 0x0e206dd4U, 0x00000000U});

  const auto& taken_output_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_continuation_target.nodes[31].plan);
  const auto graph_taken_output_jump_target = append_exact_child(
      graph_output_continuation_target, 32U,
      candidate_at(taken_output_target.queue_candidates, 0x0880bc68U),
      "graph_cpu_branch_taken_output_jump_target",
      {0x27bdffe8U, 0xafb00000U, 0x3c100882U, 0x8e10ded8U,
       0xafb40010U, 0xafb3000cU, 0x8e080148U, 0xafb20008U,
       0xafb10004U, 0xafbf0014U, 0x00808821U, 0x00a0a021U,
       0x000c09021U, 0x11000027U, 0x00e09821U});

  const auto& helper_return_branch =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_output_jump_target.nodes[32].plan);
  const auto graph_helper_return_tail = append_exact_child(
      graph_taken_output_jump_target, 33U,
      candidate_at(helper_return_branch.queue_candidates, 0x08804288U),
      "graph_cpu_branch_helper_return_tail",
      {0x2484cb04U, 0x03200008U, 0x27bd0008U});

  const auto& helper_indirect =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_return_tail.nodes[34].plan);
  const auto helper_retry_candidate =
      candidate_at(helper_indirect.queue_candidates, 0x0881b574U);
  const auto graph_helper_retry =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_helper_return_tail, 35U,
          helper_retry_candidate, "graph_cpu_branch_helper_retry",
          {{35U, 0x0881b56cU,
            "graph_cpu_branch_helper_indirect_retry"}});
  check(graph_helper_retry.succeeded() &&
            graph_helper_retry.nodes.size() == 43U &&
            graph_helper_retry.existing_aliases.size() == 4U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_helper_retry.nodes.back().plan)
                    .request.words ==
                std::vector<std::uint32_t>{
                    0x8e040000U, 0x1491fffcU, 0x00000000U},
        "helper retry did not append with its existing-host alias: " +
            graph_helper_retry.diagnostic);
  const auto& helper_retry_alias =
      graph_helper_retry.existing_aliases.back();
  check(helper_retry_alias.source_node_id == 43U &&
            helper_retry_alias.owner_node_id == 35U &&
            helper_retry_alias.candidate.pc == 0x0881b56cU &&
            helper_retry_alias.word_offset == 2U,
        "helper retry alias lost its exact owner offset");

  const auto& taken_helper_continuation =
      std::get<pd::RootedChildBlockPlan>(
          graph_helper_retry.nodes[36].plan);
  const auto graph_taken_helper_output = append_exact_child(
      graph_helper_retry, 37U,
      candidate_at(taken_helper_continuation.queue_candidates,
                   0x0880b9f4U),
      "graph_cpu_branch_taken_helper_output",
      {0x27bdfff8U, 0x3c040882U, 0x2484dfccU, 0x00002821U,
       0xafbf0004U, 0x0e201fafU, 0x24065000U});
  const auto& taken_helper_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_output.nodes[37].plan);
  const auto graph_taken_helper_target_call = append_exact_child(
      graph_taken_helper_output, 38U,
      candidate_at(taken_helper_target.queue_candidates, 0x08813bacU),
      "graph_cpu_branch_taken_helper_target_call",
      {0x00802821U, 0x24060400U, 0x0e2056e0U, 0x03a02021U});
  const auto graph_taken_helper_target_return = append_exact_child(
      graph_taken_helper_target_call, 38U,
      candidate_at(taken_helper_target.queue_candidates, 0x08813be0U),
      "graph_cpu_branch_taken_helper_target_return",
      {0x8fbf040cU, 0x03e00008U, 0x27bd0410U});

  const auto& output_continuation_return =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_target_return.nodes[38].plan);
  const auto graph_output_return_target = append_exact_child(
      graph_taken_helper_target_return, 39U,
      candidate_at(output_continuation_return.queue_candidates,
                   0x088055a0U),
      "graph_cpu_branch_output_return_target",
      {0x27bdfff8U, 0x00002821U, 0xafb00000U, 0xafbf0004U,
       0x0e202f6bU, 0x00808021U});

  const auto& output_continuation_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_return_target.nodes[39].plan);
  const auto graph_output_target_fallthrough = append_exact_child(
      graph_output_return_target, 40U,
      candidate_at(output_continuation_target.queue_candidates,
                   0x08805478U),
      "graph_cpu_branch_output_target_fallthrough",
      {0x14400004U, 0x00000000U});
  const auto graph_output_target_call_target = append_exact_child(
      graph_output_target_fallthrough, 40U,
      candidate_at(output_continuation_target.queue_candidates,
                   0x0881b750U),
      "graph_cpu_branch_output_target_call_target",
      {0x03e00008U, 0x00000000U});

  const auto& taken_output_jump_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_target_call_target.nodes[40].plan);
  const auto graph_output_loop_test = append_exact_child(
      graph_output_target_call_target, 41U,
      candidate_at(taken_output_jump_target.queue_candidates,
                   0x0880bca4U),
      "graph_cpu_branch_output_loop_test",
      {0x8d030004U, 0x28620020U, 0x1040002bU, 0x00000000U});
  const auto graph_output_loop_back = append_exact_child(
      graph_output_loop_test, 41U,
      candidate_at(taken_output_jump_target.queue_candidates,
                   0x0880bd3cU),
      "graph_cpu_branch_output_loop_back",
      {0x2608014cU, 0x0a202f29U, 0xae080148U});
  check(graph_output_loop_back.nodes.size() == 51U,
        "expanded graph frontier did not retain all exact children");

  const auto& taken_helper_output =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_loop_back.nodes[43].plan);
  const auto graph_taken_helper_format = append_exact_child(
      graph_output_loop_back, 44U,
      candidate_at(taken_helper_output.queue_candidates, 0x08807ebcU),
      "graph_cpu_branch_taken_helper_format",
      {0x2cc20010U, 0x00804821U, 0x1440002dU, 0x00804021U});
  const auto graph_taken_helper_output_call = append_exact_child(
      graph_taken_helper_format, 44U,
      candidate_at(taken_helper_output.queue_candidates, 0x0880ba10U),
      "graph_cpu_branch_taken_helper_output_call",
      {0x3c040883U, 0x24843404U, 0x00002821U,
       0x0e201fafU, 0x24061000U});

  const auto& taken_helper_target_call =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_output_call.nodes[44].plan);
  const auto graph_taken_helper_nested_call = append_exact_child(
      graph_taken_helper_output_call, 45U,
      candidate_at(taken_helper_target_call.queue_candidates,
                   0x08813bbcU),
      "graph_cpu_branch_taken_helper_nested_call",
      {0x03a02021U, 0x2405002fU, 0x0e205759U, 0xa3a00400U});
  const auto graph_taken_helper_mask = append_exact_child(
      graph_taken_helper_nested_call, 45U,
      candidate_at(taken_helper_target_call.queue_candidates,
                   0x08815b80U),
      "graph_cpu_branch_taken_helper_mask",
      {0x00803821U, 0x30a20003U, 0x10400011U, 0x2cc20004U});

  const auto& output_return_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_mask.nodes[46].plan);
  const auto graph_output_state_test = append_exact_child(
      graph_taken_helper_mask, 47U,
      candidate_at(output_return_target.queue_candidates, 0x088055b8U),
      "graph_cpu_branch_output_state_test",
      {0x3c040882U, 0x8c84ded8U, 0x8c82003cU,
       0x10400003U, 0x00000000U});
  const auto graph_output_worker = append_exact_child(
      graph_output_state_test, 47U,
      candidate_at(output_return_target.queue_candidates, 0x0880bdacU),
      "graph_cpu_branch_output_worker",
      {0x27bdffd0U, 0xafb70024U, 0x3c170882U, 0x8ef7ded8U,
       0xafbe0028U, 0xafb60020U, 0xafb40018U, 0xafbf002cU,
       0xafb5001cU, 0xafb30014U, 0xafb20010U, 0xafb1000cU,
       0xafb00008U, 0xafa40000U, 0x00a0a021U, 0x26f60148U,
       0x241e0001U, 0x8ef20148U, 0x12400013U, 0x02c0a821U});

  const auto graph_output_initialized =
      pd::append_rooted_discovery_alias_group(
          loaded, catalog, graph_output_worker, 48U,
          "graph_cpu_branch_output_initialized_group",
          {{0x0880548cU,
            "graph_cpu_branch_output_initialized_entry"},
           {0x08805480U,
            "graph_cpu_branch_output_initialized_host"}});
  check(graph_output_initialized.succeeded() &&
            graph_output_initialized.nodes.size() == 58U,
        "output initialized alias cohort did not append: " +
            graph_output_initialized.diagnostic);
  const auto& output_initialized =
      std::get<pd::RootedAliasGroupPlan>(
          graph_output_initialized.nodes.back().plan);
  check(output_initialized.shared_request.words ==
                std::vector<std::uint32_t>{
                    0x3c030882U, 0x24020001U, 0xac62df00U,
                    0x3c020882U, 0x8c42df00U, 0x1040000bU,
                    0x00000000U} &&
            output_initialized.entries.size() == 2U &&
            output_initialized.entries[0].candidate.pc ==
                0x08805480U &&
            output_initialized.entries[1].candidate.pc ==
                0x0880548cU,
        "output initialized alias cohort lost its exact host or wrappers");

  const auto& output_loop_test =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_initialized.nodes[49].plan);
  const auto graph_output_loop_body = append_exact_child(
      graph_output_initialized, 50U,
      candidate_at(output_loop_test.queue_candidates, 0x0880bcb4U),
      "graph_cpu_branch_output_loop_body",
      {0x12200013U, 0x24620002U});
  const auto graph_output_loop_exit = append_exact_child(
      graph_output_loop_body, 50U,
      candidate_at(output_loop_test.queue_candidates, 0x0880bd5cU),
      "graph_cpu_branch_output_loop_exit",
      {0x3c020880U, 0x2442741cU, 0x14400003U, 0x00000000U});
  check(graph_output_loop_exit.nodes.size() == 60U,
        "60-node graph frontier did not retain exact ownership");

  const auto& taken_helper_format =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_loop_exit.nodes[51].plan);
  const auto graph_format_component = append_exact_child(
      graph_output_loop_exit, 52U,
      candidate_at(taken_helper_format.queue_candidates, 0x08807eccU),
      "graph_cpu_branch_format_component",
      {0x30870003U, 0x50e0000fU, 0x30a500ffU});
  const auto graph_format_zero = append_exact_child(
      graph_format_component, 52U,
      candidate_at(taken_helper_format.queue_candidates, 0x08807f7cU),
      "graph_cpu_branch_format_zero",
      {0x10c00006U, 0x00000000U});

  const auto& taken_helper_output_call =
      std::get<pd::RootedChildBlockPlan>(
          graph_format_zero.nodes[52].plan);
  const auto graph_taken_helper_emit = append_exact_child(
      graph_format_zero, 53U,
      candidate_at(taken_helper_output_call.queue_candidates,
                   0x0880ba24U),
      "graph_cpu_branch_taken_helper_emit",
      {0x0e206dd8U, 0x00000000U});

  const auto& taken_helper_nested_call =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_emit.nodes[53].plan);
  const auto nested_call_continuation =
      candidate_at(taken_helper_nested_call.queue_candidates,
                   0x08813bccU);
  const auto graph_nested_call_continuation =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_taken_helper_emit, 54U,
          nested_call_continuation,
          "graph_cpu_branch_nested_call_continuation",
          {{46U, 0x08813be4U,
            "graph_cpu_branch_nested_call_return_alias"}});
  check(graph_nested_call_continuation.succeeded() &&
            graph_nested_call_continuation.nodes.size() == 64U &&
            graph_nested_call_continuation.existing_aliases.size() == 5U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_nested_call_continuation.nodes.back().plan)
                    .request.words ==
                std::vector<std::uint32_t>{
                    0x10400005U, 0x8fbf040cU},
        "nested call continuation did not bind its return alias: " +
            graph_nested_call_continuation.diagnostic);
  const auto& nested_return_alias =
      graph_nested_call_continuation.existing_aliases.back();
  check(nested_return_alias.source_node_id == 64U &&
            nested_return_alias.owner_node_id == 46U &&
            nested_return_alias.candidate.pc == 0x08813be4U &&
            nested_return_alias.word_offset == 1U,
        "nested call return alias lost its exact owner offset");
  const auto graph_taken_helper_nested_target = append_exact_child(
      graph_nested_call_continuation, 54U,
      candidate_at(taken_helper_nested_call.queue_candidates,
                   0x08815d64U),
      "graph_cpu_branch_taken_helper_nested_target",
      {0x27bdfff0U, 0xafb00004U, 0xafbf000cU, 0xafb10008U,
       0x00a08021U, 0x10a0000fU, 0x00801021U});

  const auto& taken_helper_mask =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_nested_target.nodes[54].plan);
  const auto graph_mask_count = append_exact_child(
      graph_taken_helper_nested_target, 55U,
      candidate_at(taken_helper_mask.queue_candidates, 0x08815b90U),
      "graph_cpu_branch_mask_count",
      {0x10c0000dU, 0x24c6ffffU});
  const auto graph_mask_emit = append_exact_child(
      graph_mask_count, 55U,
      candidate_at(taken_helper_mask.queue_candidates, 0x08815bd0U),
      "graph_cpu_branch_mask_emit",
      {0x14400013U, 0x00c01821U});

  const auto& output_state_test =
      std::get<pd::RootedChildBlockPlan>(
          graph_mask_emit.nodes[55].plan);
  const auto graph_output_indirect = append_exact_child(
      graph_mask_emit, 56U,
      candidate_at(output_state_test.queue_candidates, 0x088055ccU),
      "graph_cpu_branch_output_indirect",
      {0x0040f809U, 0x00000000U});
  const auto graph_output_report = append_exact_child(
      graph_output_indirect, 56U,
      candidate_at(output_state_test.queue_candidates, 0x088055d4U),
      "graph_cpu_branch_output_report",
      {0x0e202c7cU, 0x02002021U});

  const auto& output_worker =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_report.nodes[56].plan);
  const auto graph_output_worker_loop = append_exact_child(
      graph_output_report, 57U,
      candidate_at(output_worker.queue_candidates, 0x0880bdfcU),
      "graph_cpu_branch_output_worker_loop",
      {0x8e420004U, 0x2451ffffU, 0x0620000bU, 0x24420001U});
  const auto graph_output_worker_return = append_exact_child(
      graph_output_worker_loop, 57U,
      candidate_at(output_worker.queue_candidates, 0x0880be44U),
      "graph_cpu_branch_output_worker_return",
      {0x8fbf002cU, 0x8fbe0028U, 0x8fb70024U, 0x8fb60020U,
       0x8fb5001cU, 0x8fb40018U, 0x8fb30014U, 0x8fb20010U,
       0x8fb1000cU, 0x8fb00008U, 0x03e00008U, 0x27bd0030U});

  const auto& output_initialized_group =
      std::get<pd::RootedAliasGroupPlan>(
          graph_output_worker_return.nodes[57].plan);
  const auto graph_output_initialized_report = append_exact_child(
      graph_output_worker_return, 58U,
      candidate_at(output_initialized_group.queue_candidates,
                   0x0880549cU),
      "graph_cpu_branch_output_initialized_report",
      {0x3c020882U, 0x2444bd10U, 0x24050001U, 0x00003021U,
       0x00003821U, 0x3c020882U, 0x2448cb10U, 0x24090004U,
       0x0e206dd4U, 0x00000000U});
  const auto graph_output_initialized_test = append_exact_child(
      graph_output_initialized_report, 58U,
      candidate_at(output_initialized_group.queue_candidates,
                   0x088054c4U),
      "graph_cpu_branch_output_initialized_test",
      {0x3c020882U, 0x8c42df00U, 0x14400003U, 0x00000000U});

  const auto& output_loop_body =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_initialized_test.nodes[58].plan);
  const auto graph_output_loop_store = append_exact_child(
      graph_output_initialized_test, 59U,
      candidate_at(output_loop_body.queue_candidates, 0x0880bcbcU),
      "graph_cpu_branch_output_loop_store",
      {0x8d060004U, 0x8d050188U, 0x24020001U, 0x24630022U,
       0x24c40042U, 0x00c23804U, 0x00031880U, 0x00042080U,
       0x01031821U, 0x00a72825U, 0x01042021U, 0x24020002U,
       0xac720000U, 0xac930000U, 0x12220014U, 0xad050188U});
  const auto graph_output_loop_return = append_exact_child(
      graph_output_loop_store, 59U,
      candidate_at(output_loop_body.queue_candidates, 0x0880bd04U),
      "graph_cpu_branch_output_loop_return",
      {0x00021080U, 0x01021021U, 0x24630001U, 0xac540000U,
       0xad030004U, 0x00001021U, 0x8fbf0014U, 0x8fb40010U,
       0x8fb3000cU, 0x8fb20008U, 0x8fb10004U, 0x8fb00000U,
       0x03e00008U, 0x27bd0018U});

  const auto& output_loop_exit =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_loop_return.nodes[59].plan);
  const auto graph_output_loop_report =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_output_loop_return, 60U,
          candidate_at(output_loop_exit.queue_candidates, 0x0880bd6cU),
          "graph_cpu_branch_output_loop_report",
          {{75U, 0x0880bd1cU,
            "graph_cpu_branch_output_loop_epilogue_alias"}});
  check(graph_output_loop_report.succeeded() &&
            graph_output_loop_report.nodes.size() == 76U &&
            graph_output_loop_report.existing_aliases.size() == 6U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_output_loop_report.nodes.back().plan)
                    .request.words ==
                std::vector<std::uint32_t>{
                    0x0a202f47U, 0x2402ffffU},
        "output loop report did not bind its epilogue alias: " +
            graph_output_loop_report.diagnostic);
  const auto& output_epilogue_alias =
      graph_output_loop_report.existing_aliases.back();
  check(output_epilogue_alias.source_node_id == 76U &&
            output_epilogue_alias.owner_node_id == 75U &&
            output_epilogue_alias.candidate.pc == 0x0880bd1cU &&
            output_epilogue_alias.word_offset == 6U,
        "output loop epilogue alias lost its exact owner offset");
  const auto graph_output_loop_indirect = append_exact_child(
      graph_output_loop_report, 60U,
      candidate_at(output_loop_exit.queue_candidates, 0x0880bd74U),
      "graph_cpu_branch_output_loop_indirect",
      {0x0040f809U, 0x24040190U});
  check(graph_output_loop_indirect.nodes.size() == 77U,
        "77-node graph frontier did not retain exact ownership");

  const auto& format_component =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_loop_indirect.nodes[60].plan);
  const auto graph_format_component_loop =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_output_loop_indirect, 61U,
          candidate_at(format_component.queue_candidates, 0x08807ed8U),
          "graph_cpu_branch_format_component_loop",
          {{78U, 0x08807eecU,
            "graph_cpu_branch_format_component_loop_body"}});
  check(graph_format_component_loop.succeeded() &&
            graph_format_component_loop.nodes.size() == 78U &&
            graph_format_component_loop.existing_aliases.size() == 7U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_format_component_loop.nodes.back().plan)
                    .request.words ==
                std::vector<std::uint32_t>{
                    0x24820004U, 0x00471023U, 0x7c052420U,
                    0x01201821U, 0xa0640000U, 0x24630001U,
                    0x5462fffeU, 0xa0640000U},
        "format component loop did not bind its self alias: " +
            graph_format_component_loop.diagnostic);
  const auto& format_component_alias =
      graph_format_component_loop.existing_aliases.back();
  check(format_component_alias.source_node_id == 78U &&
            format_component_alias.owner_node_id == 78U &&
            format_component_alias.candidate.pc == 0x08807eecU &&
            format_component_alias.word_offset == 5U,
        "format component self alias lost its exact offset");
  const auto graph_format_component_pack = append_exact_child(
      graph_format_component_loop, 61U,
      candidate_at(format_component.queue_candidates, 0x08807f10U),
      "graph_cpu_branch_format_component_pack",
      {0x01003821U, 0x10a00005U, 0x00a01821U});
  const auto graph_format_component_expanded =
      pd::expand_rooted_discovery_owner_backward(
          loaded, catalog, graph_format_component_pack, 78U,
          0x08807ef8U, 79U,
          "graph_cpu_branch_format_component_expanded_host");
  check(graph_format_component_expanded.succeeded() &&
            graph_format_component_expanded.nodes.size() == 79U &&
            graph_format_component_expanded.owner_expansions.size() == 2U,
        "0x08807ef8 did not expand the format component owner: " +
            graph_format_component_expanded.diagnostic);
  const auto& format_component_expansion =
      graph_format_component_expanded.owner_expansions.back();
  check(format_component_expansion.source_node_id == 78U &&
            format_component_expansion.owner_node_id == 79U &&
            format_component_expansion.owner_word_offset == 6U &&
            format_component_expansion.shared_plan.request.words ==
                std::vector<std::uint32_t>{
                    0x00071027U, 0x24c3fffbU, 0x24440005U,
                    0x00623023U, 0x01244021U, 0x30a500ffU,
                    0x01003821U, 0x10a00005U, 0x00a01821U},
        "format component expansion lost its exact prefix or suffix");

  const auto& format_zero =
      std::get<pd::RootedChildBlockPlan>(
          graph_format_component_expanded.nodes[61].plan);
  const auto graph_format_zero_loop =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_format_component_expanded, 62U,
          candidate_at(format_zero.queue_candidates, 0x08807f84U),
          "graph_cpu_branch_format_zero_loop",
          {{80U, 0x08807f88U,
            "graph_cpu_branch_format_zero_loop_body"}});
  check(graph_format_zero_loop.succeeded() &&
            graph_format_zero_loop.nodes.size() == 80U &&
            graph_format_zero_loop.existing_aliases.size() == 8U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_format_zero_loop.nodes.back().plan)
                    .request.words ==
                std::vector<std::uint32_t>{
                    0x7c051420U, 0x24c6ffffU, 0xa1020000U,
                    0x14c0fffdU, 0x25080001U},
        "format zero loop did not bind its self alias: " +
            graph_format_zero_loop.diagnostic);
  const auto& format_zero_alias =
      graph_format_zero_loop.existing_aliases.back();
  check(format_zero_alias.source_node_id == 80U &&
            format_zero_alias.owner_node_id == 80U &&
            format_zero_alias.candidate.pc == 0x08807f88U &&
            format_zero_alias.word_offset == 1U,
        "format zero self alias lost its exact offset");
  const auto graph_format_zero_return = append_exact_child(
      graph_format_zero_loop, 62U,
      candidate_at(format_zero.queue_candidates, 0x08807f98U),
      "graph_cpu_branch_format_zero_return",
      {0x03e00008U, 0x01201021U});

  const auto& taken_helper_emit =
      std::get<pd::RootedChildBlockPlan>(
          graph_format_zero_return.nodes[62].plan);
  const auto graph_taken_helper_emit_branch = append_exact_child(
      graph_format_zero_return, 63U,
      candidate_at(taken_helper_emit.queue_candidates, 0x0880ba2cU),
      "graph_cpu_branch_taken_helper_emit_branch",
      {0x0440000aU, 0x00401821U});
  const auto graph_taken_helper_emit_return = append_exact_child(
      graph_taken_helper_emit_branch, 63U,
      candidate_at(taken_helper_emit.queue_candidates, 0x0881b760U),
      "graph_cpu_branch_taken_helper_emit_return",
      {0x03e00008U, 0x00000000U});

  const auto& nested_call_continuation_plan =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_emit_return.nodes[63].plan);
  const auto graph_nested_call_followup = append_exact_child(
      graph_taken_helper_emit_return, 64U,
      candidate_at(nested_call_continuation_plan.queue_candidates,
                   0x08813bd4U),
      "graph_cpu_branch_nested_call_followup",
      {0xa0400001U, 0x0e2055b3U, 0x03a02021U});

  const auto& taken_helper_nested_target =
      std::get<pd::RootedChildBlockPlan>(
          graph_nested_call_followup.nodes[64].plan);
  const auto graph_nested_target_call = append_exact_child(
      graph_nested_call_followup, 65U,
      candidate_at(taken_helper_nested_target.queue_candidates,
                   0x08815d80U),
      "graph_cpu_branch_nested_target_call",
      {0x0a205763U, 0x00008821U});
  const auto graph_nested_target_return = append_exact_child(
      graph_nested_target_call, 65U,
      candidate_at(taken_helper_nested_target.queue_candidates,
                   0x08815db8U),
      "graph_cpu_branch_nested_target_return",
      {0x8fbf000cU, 0x8fb10008U, 0x8fb00004U,
       0x0a2061d9U, 0x27bd0010U});

  const auto& mask_count =
      std::get<pd::RootedChildBlockPlan>(
          graph_nested_target_return.nodes[65].plan);
  const auto graph_mask_count_loop =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_nested_target_return, 66U,
          candidate_at(mask_count.queue_candidates, 0x08815b98U),
          "graph_cpu_branch_mask_count_loop",
          {{55U, 0x08815b84U,
            "graph_cpu_branch_mask_count_loop_restart"}});
  check(graph_mask_count_loop.succeeded() &&
            graph_mask_count_loop.nodes.size() == 87U &&
            graph_mask_count_loop.existing_aliases.size() == 9U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_mask_count_loop.nodes.back().plan)
                    .request.words ==
                std::vector<std::uint32_t>{
                    0x90a20000U, 0x24a50001U, 0xa0e20000U,
                    0x1440fff7U, 0x24e70001U},
        "mask count loop did not bind its ancestor restart alias: " +
            graph_mask_count_loop.diagnostic);
  const auto& mask_count_restart_alias =
      graph_mask_count_loop.existing_aliases.back();
  check(mask_count_restart_alias.source_node_id == 87U &&
            mask_count_restart_alias.owner_node_id == 55U &&
            mask_count_restart_alias.candidate.pc == 0x08815b84U &&
            mask_count_restart_alias.word_offset == 1U,
        "mask count restart alias lost its exact owner offset");
  const auto graph_mask_count_return = append_exact_child(
      graph_mask_count_loop, 66U,
      candidate_at(mask_count.queue_candidates, 0x08815bc8U),
      "graph_cpu_branch_mask_count_return",
      {0x03e00008U, 0x00801021U});

  const auto& mask_emit =
      std::get<pd::RootedChildBlockPlan>(
          graph_mask_count_return.nodes[66].plan);
  const auto graph_mask_emit_loop = append_exact_child(
      graph_mask_count_return, 67U,
      candidate_at(mask_emit.queue_candidates, 0x08815bd8U),
      "graph_cpu_branch_mask_emit_loop",
      {0x30c60003U, 0x00661823U, 0x90a20000U, 0x90a80001U,
       0x90a90002U, 0x90aa0003U, 0x2463fffcU, 0x24a50004U,
       0x1040001fU, 0xa0e20000U});
  const auto graph_mask_emit_back = append_exact_child(
      graph_mask_emit_loop, 67U,
      candidate_at(mask_emit.queue_candidates, 0x08815c20U),
      "graph_cpu_branch_mask_emit_back",
      {0x00e63021U, 0x10e6ffe8U, 0x24e30001U});

  const auto& output_report =
      std::get<pd::RootedChildBlockPlan>(
          graph_mask_emit_back.nodes[68].plan);
  const auto graph_output_report_body = append_exact_child(
      graph_mask_emit_back, 69U,
      candidate_at(output_report.queue_candidates, 0x088055dcU),
      "graph_cpu_branch_output_report_body",
      {0x27bdfff0U, 0xafb10004U, 0xafb00000U, 0xafbf000cU,
       0xafb20008U, 0x00a08021U, 0x10a00034U, 0x00808821U});
  const auto graph_output_report_helper = append_exact_child(
      graph_output_report_body, 69U,
      candidate_at(output_report.queue_candidates, 0x0880b1f0U),
      "graph_cpu_branch_output_report_helper",
      {0x27bdfff8U, 0x3c020000U, 0x24420000U, 0xafb00000U,
       0xafbf0004U, 0x14400009U, 0x00808021U});

  const auto& output_worker_loop =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_report_helper.nodes[69].plan);
  const auto graph_output_worker_continue = append_exact_child(
      graph_output_report_helper, 70U,
      candidate_at(output_worker_loop.queue_candidates, 0x0880be0cU),
      "graph_cpu_branch_output_worker_continue",
      {0x00021080U, 0x02428021U, 0x52800017U, 0x8e420004U});
  const auto graph_output_worker_check = append_exact_child(
      graph_output_worker_continue, 70U,
      candidate_at(output_worker_loop.queue_candidates, 0x0880be34U),
      "graph_cpu_branch_output_worker_check",
      {0x3c020880U, 0x24427408U, 0x54400030U, 0x8e420004U});

  const auto& output_initialized_test =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_worker_check.nodes[72].plan);
  const auto graph_output_initialized_call = append_exact_child(
      graph_output_worker_check, 73U,
      candidate_at(output_initialized_test.queue_candidates,
                   0x088054d4U),
      "graph_cpu_branch_output_initialized_call",
      {0x0e20143cU, 0x00000000U});
  const auto graph_output_initialized_finish = append_exact_child(
      graph_output_initialized_call, 73U,
      candidate_at(output_initialized_test.queue_candidates,
                   0x088054dcU),
      "graph_cpu_branch_output_initialized_finish",
      {0x3c020882U, 0x2444b7f0U, 0x0e201563U, 0x00000000U});

  const auto& output_loop_store =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_initialized_finish.nodes[73].plan);
  const auto graph_output_loop_merge = append_exact_child(
      graph_output_initialized_finish, 74U,
      candidate_at(output_loop_store.queue_candidates, 0x0880bd48U),
      "graph_cpu_branch_output_loop_merge",
      {0x8d02018cU, 0x00c01821U, 0x00471025U,
       0x0a202f40U, 0xad02018cU});
  const auto graph_output_loop_owner_expanded =
      pd::expand_rooted_discovery_owner_backward(
          loaded, catalog, graph_output_loop_merge, 74U,
          0x0880bcfcU, 75U,
          "graph_cpu_branch_output_loop_expanded_host",
          {{97U, 0x0880bd00U,
            "graph_cpu_branch_output_loop_return_entry"}});
  check(graph_output_loop_owner_expanded.succeeded() &&
            graph_output_loop_owner_expanded.nodes.size() == 97U &&
            graph_output_loop_owner_expanded.owner_expansions.size() == 3U,
        "0x0880bcfc did not expand the output-loop return owner: " +
            graph_output_loop_owner_expanded.diagnostic);
  const auto& output_loop_expansion =
      graph_output_loop_owner_expanded.owner_expansions.back();
  check(output_loop_expansion.source_node_id == 74U &&
            output_loop_expansion.owner_node_id == 75U &&
            output_loop_expansion.owner_word_offset == 2U &&
            output_loop_expansion.interior_aliases.size() == 1U &&
            output_loop_expansion.interior_aliases[0].source_node_id ==
                97U &&
            output_loop_expansion.interior_aliases[0].candidate.pc ==
                0x0880bd00U &&
            output_loop_expansion.interior_aliases[0].word_offset == 1U,
        "output-loop expansion lost its prefix or 0x0880bd00 entry");

  const auto& output_loop_indirect =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_loop_owner_expanded.nodes[76].plan);
  const auto graph_output_loop_indirect_test = append_exact_child(
      graph_output_loop_owner_expanded, 77U,
      candidate_at(output_loop_indirect.queue_candidates, 0x0880bd7cU),
      "graph_cpu_branch_output_loop_indirect_test",
      {0x1040fffbU, 0x00404021U});
  check(graph_output_loop_indirect_test.nodes.size() == 98U,
        "98-node graph frontier did not retain exact ownership");

  const auto graph_format_pack_group =
      pd::append_rooted_discovery_alias_group(
          loaded, catalog, graph_output_loop_indirect_test, 79U,
          "graph_cpu_branch_format_pack_group",
          {{0x08807f2cU,
            "graph_cpu_branch_format_pack_entry"},
           {0x08807f1cU,
            "graph_cpu_branch_format_pack_host"}});
  check(graph_format_pack_group.succeeded() &&
            graph_format_pack_group.nodes.size() == 99U,
        "format pack alias cohort did not append: " +
            graph_format_pack_group.diagnostic);
  const auto& format_pack_group =
      std::get<pd::RootedAliasGroupPlan>(
          graph_format_pack_group.nodes.back().plan);
  check(format_pack_group.shared_request.words ==
                std::vector<std::uint32_t>{
                    0x00051200U, 0x00451025U, 0x00021c00U,
                    0x00621825U, 0x000610c2U, 0x1040001bU,
                    0x30c60007U} &&
            format_pack_group.entries[0].candidate.pc == 0x08807f1cU &&
            format_pack_group.entries[1].candidate.pc == 0x08807f2cU,
        "format pack alias cohort lost its exact host or entry");

  const auto graph_taken_helper_emit_group =
      pd::append_rooted_discovery_alias_group(
          loaded, catalog, graph_format_pack_group, 82U,
          "graph_cpu_branch_taken_helper_emit_group",
          {{0x0880ba58U,
            "graph_cpu_branch_taken_helper_emit_entry"},
           {0x0880ba34U,
            "graph_cpu_branch_taken_helper_emit_host"}});
  check(graph_taken_helper_emit_group.succeeded() &&
            graph_taken_helper_emit_group.nodes.size() == 100U,
        "taken-helper emit alias cohort did not append: " +
            graph_taken_helper_emit_group.diagnostic);
  const auto& taken_helper_emit_group =
      std::get<pd::RootedAliasGroupPlan>(
          graph_taken_helper_emit_group.nodes.back().plan);
  check(taken_helper_emit_group.shared_request.base_pc ==
                0x0880ba34U &&
            taken_helper_emit_group.entries.size() == 2U &&
            taken_helper_emit_group.entries[0].candidate.pc ==
                0x0880ba34U &&
            taken_helper_emit_group.entries[1].candidate.pc ==
                0x0880ba58U,
        "taken-helper emit alias cohort lost its exact wrappers");

  const auto& nested_call_followup =
      std::get<pd::RootedChildBlockPlan>(
          graph_taken_helper_emit_group.nodes[83].plan);
  const auto graph_nested_followup_target = append_exact_child(
      graph_taken_helper_emit_group, 84U,
      candidate_at(nested_call_followup.queue_candidates, 0x088156ccU),
      "graph_cpu_branch_nested_followup_target",
      {0x27bdfbf0U, 0x03a02821U, 0xafbf040cU,
       0x0e204e52U, 0x24060400U});

  const auto& nested_target_call =
      std::get<pd::RootedChildBlockPlan>(
          graph_nested_followup_target.nodes[84].plan);
  const auto graph_nested_target_call_body = append_exact_child(
      graph_nested_followup_target, 85U,
      candidate_at(nested_target_call.queue_candidates, 0x08815d8cU),
      "graph_cpu_branch_nested_target_call_body",
      {0x00402021U, 0x0e2061d9U, 0x02002821U});

  const auto& nested_target_return =
      std::get<pd::RootedChildBlockPlan>(
          graph_nested_target_call_body.nodes[85].plan);
  const auto graph_nested_return_target = append_exact_child(
      graph_nested_target_call_body, 86U,
      candidate_at(nested_target_return.queue_candidates, 0x08818764U),
      "graph_cpu_branch_nested_return_target",
      {0x30a600ffU, 0x10c00012U, 0x00801821U});

  const auto& mask_count_loop =
      std::get<pd::RootedChildBlockPlan>(
          graph_nested_return_target.nodes[86].plan);
  const auto graph_mask_count_loop_exit = append_exact_child(
      graph_nested_return_target, 87U,
      candidate_at(mask_count_loop.queue_candidates, 0x08815bacU),
      "graph_cpu_branch_mask_count_loop_exit",
      {0x00e61021U, 0x10e20005U, 0x00000000U});

  const auto& mask_emit_loop =
      std::get<pd::RootedChildBlockPlan>(
          graph_mask_count_loop_exit.nodes[88].plan);
  const auto graph_mask_emit_tail = append_exact_child(
      graph_mask_count_loop_exit, 89U,
      candidate_at(mask_emit_loop.queue_candidates, 0x08815c78U),
      "graph_cpu_branch_mask_emit_tail",
      {0x24630001U, 0x24e7ffffU, 0x24630001U,
       0x24e7ffffU, 0x24630001U, 0x24e7ffffU,
       0x00661821U, 0x1060ffccU, 0x24e80004U});
  const auto graph_mask_emit_zero =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_mask_emit_tail, 89U,
          candidate_at(mask_emit_loop.queue_candidates, 0x08815c00U),
          "graph_cpu_branch_mask_emit_zero",
          {{105U, 0x08815c80U,
            "graph_cpu_branch_mask_emit_tail_entry"}});
  check(graph_mask_emit_zero.succeeded() &&
            graph_mask_emit_zero.nodes.size() == 106U &&
            graph_mask_emit_zero.existing_aliases.size() == 10U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_mask_emit_zero.nodes.back().plan)
                    .request.words ==
                std::vector<std::uint32_t>{
                    0x1100001fU, 0xa0e80001U},
        "mask emit zero path did not bind the tail entry: " +
            graph_mask_emit_zero.diagnostic);
  const auto& mask_emit_tail_alias =
      graph_mask_emit_zero.existing_aliases.back();
  check(mask_emit_tail_alias.source_node_id == 106U &&
            mask_emit_tail_alias.owner_node_id == 105U &&
            mask_emit_tail_alias.candidate.pc == 0x08815c80U &&
            mask_emit_tail_alias.word_offset == 2U,
        "mask emit tail alias lost its exact owner offset");

  const auto& mask_emit_back =
      std::get<pd::RootedChildBlockPlan>(
          graph_mask_emit_zero.nodes[89].plan);
  const auto graph_mask_emit_continue = append_exact_child(
      graph_mask_emit_zero, 90U,
      candidate_at(mask_emit_back.queue_candidates, 0x08815c2cU),
      "graph_cpu_branch_mask_emit_continue",
      {0x90a20000U, 0x10400009U, 0xa0e20000U});

  const auto& output_report_body =
      std::get<pd::RootedChildBlockPlan>(
          graph_mask_emit_continue.nodes[90].plan);
  const auto graph_output_report_call = append_exact_child(
      graph_mask_emit_continue, 91U,
      candidate_at(output_report_body.queue_candidates, 0x088055fcU),
      "graph_cpu_branch_output_report_call",
      {0x0e201678U, 0x00000000U});
  const auto graph_output_report_return = append_exact_child(
      graph_output_report_call, 91U,
      candidate_at(output_report_body.queue_candidates, 0x088056c8U),
      "graph_cpu_branch_output_report_return",
      {0x8fbf000cU, 0x00009021U, 0x02401021U, 0x8fb20008U,
       0x8fb10004U, 0x8fb00000U, 0x03e00008U, 0x27bd0010U});

  const auto& output_report_helper =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_report_return.nodes[91].plan);
  const auto graph_output_report_helper_call = append_exact_child(
      graph_output_report_return, 92U,
      candidate_at(output_report_helper.queue_candidates, 0x0880b20cU),
      "graph_cpu_branch_output_report_helper_call",
      {0x0e202d4bU, 0x00000000U});
  const auto graph_output_report_helper_test = append_exact_child(
      graph_output_report_helper_call, 92U,
      candidate_at(output_report_helper.queue_candidates, 0x0880b22cU),
      "graph_cpu_branch_output_report_helper_test",
      {0x14800003U, 0x00000000U});

  const auto& output_worker_continue =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_report_helper_test.nodes[92].plan);
  const auto graph_output_worker_inner = append_exact_child(
      graph_output_report_helper_test, 93U,
      candidate_at(output_worker_continue.queue_candidates, 0x0880be1cU),
      "graph_cpu_branch_output_worker_inner",
      {0x8e020100U, 0x50540014U, 0x8e420004U});
  const auto graph_output_worker_compare = append_exact_child(
      graph_output_worker_inner, 93U,
      candidate_at(output_worker_continue.queue_candidates, 0x0880be74U),
      "graph_cpu_branch_output_worker_compare",
      {0x2442ffffU, 0x1051001bU, 0x8e060000U});

  const auto& output_worker_check =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_worker_compare.nodes[93].plan);
  const auto graph_output_worker_next = append_exact_child(
      graph_output_worker_compare, 94U,
      candidate_at(output_worker_check.queue_candidates, 0x0880bf00U),
      "graph_cpu_branch_output_worker_next",
      {0x1440000bU, 0x8e420000U});

  const auto& output_initialized_call =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_worker_next.nodes[94].plan);
  const auto graph_output_initialized_call_target = append_exact_child(
      graph_output_worker_next, 95U,
      candidate_at(output_initialized_call.queue_candidates, 0x088050f0U),
      "graph_cpu_branch_output_initialized_call_target",
      {0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
       0xafc00000U, 0x3c020882U, 0x2444bd00U, 0x3c020880U,
       0x24455088U, 0x24060011U, 0x24070fa0U, 0x00004021U,
       0x00004821U, 0x0e206df2U, 0x00000000U});

  const auto& output_initialized_finish =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_initialized_call_target.nodes[95].plan);
  const auto graph_output_initialized_finish_call = append_exact_child(
      graph_output_initialized_call_target, 96U,
      candidate_at(output_initialized_finish.queue_candidates,
                   0x088054ecU),
      "graph_cpu_branch_output_initialized_finish_call",
      {0x0e201365U, 0x00000000U});

  const auto& output_loop_indirect_test =
      std::get<pd::RootedChildBlockPlan>(
          graph_output_initialized_finish_call.nodes[97].plan);
  const auto graph_output_loop_reset = append_exact_child(
      graph_output_initialized_finish_call, 98U,
      candidate_at(output_loop_indirect_test.queue_candidates,
                   0x0880bd84U),
      "graph_cpu_branch_output_loop_reset",
      {0x8e020148U, 0xad000004U, 0xad000188U, 0xad020000U,
       0xad00018cU, 0xae080148U, 0x1220ffd8U, 0x00001821U});
  check(graph_output_loop_reset.nodes.size() == 117U,
        "117-node graph frontier did not retain exact ownership");

  const auto graph_converged =
      pd::resolve_rooted_discovery_existing_entries(
          loaded, catalog, graph_output_loop_reset,
          {{21U, 18U, 0x08804068U},
           {23U, 24U, 0x0880408cU},
           {25U, 26U, 0x0880426cU},
           {33U, 34U, 0x08804294U},
           {39U, 0U, 0x088040acU},
           {43U, 36U, 0x0881b580U},
           {51U, 50U, 0x0880bca4U},
           {53U, 52U, 0x08807ebcU},
           {68U, 69U, 0x088055d4U},
           {72U, 73U, 0x088054c4U},
           {72U, 49U, 0x0881b750U},
           {80U, 81U, 0x08807f98U},
           {84U, 46U, 0x08813be0U},
           {90U, 88U, 0x08815bc8U},
           {105U, 88U, 0x08815bc8U},
           {94U, 71U, 0x0880be44U},
           {95U, 96U, 0x088054dcU},
           {96U, 32U, 0x0880558cU},
           {98U, 76U, 0x0880bd6cU},
           {102U, 103U, 0x08818764U},
           {104U, 88U, 0x08815bc8U},
           {112U, 113U, 0x0880be74U},
           {115U, 8U, 0x0881b7c8U},
           {117U, 75U, 0x0880bd00U}});
  check(graph_converged.succeeded() &&
            graph_converged.nodes.size() == 117U &&
            graph_converged.existing_entry_resolutions.size() == 24U,
        "exact-entry convergence batch did not replay atomically: " +
            graph_converged.diagnostic);

  const auto deep_candidate =
      [&](const pd::RootedDiscoveryGraphPlan& graph,
          const std::uint32_t parent_node_id,
          const std::uint32_t pc) -> const pd::RootedQueueCandidate& {
    const auto& stored = graph.nodes[parent_node_id - 1U].plan;
    const auto& queue =
        std::holds_alternative<pd::RootedChildBlockPlan>(stored)
            ? std::get<pd::RootedChildBlockPlan>(stored).queue_candidates
            : std::get<pd::RootedAliasGroupPlan>(stored).queue_candidates;
    return candidate_at(queue, pc);
  };
  const auto append_deep =
      [&](const pd::RootedDiscoveryGraphPlan& graph,
          const std::uint32_t parent_node_id,
          const std::uint32_t pc, const std::string& symbol) {
    const auto next = pd::append_rooted_discovery_child_block(
        loaded, catalog, graph, parent_node_id,
        deep_candidate(graph, parent_node_id, pc), symbol);
    check(next.succeeded() &&
              next.nodes.size() == graph.nodes.size() + 1U &&
              std::get<pd::RootedChildBlockPlan>(
                  next.nodes.back().plan)
                      .request.base_pc == pc,
          symbol + " did not append its deep graph block: " +
              next.diagnostic);
    return next;
  };

  const auto graph_format_copy_loop =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_converged, 99U,
          deep_candidate(graph_converged, 99U, 0x08807f38U),
          "graph_cpu_branch_format_copy_loop",
          {{118U, 0x08807f40U,
            "graph_cpu_branch_format_copy_loop_body"}});
  check(graph_format_copy_loop.succeeded() &&
            graph_format_copy_loop.nodes.size() == 118U,
        "format copy loop did not bind its self alias: " +
            graph_format_copy_loop.diagnostic);
  auto graph_deep = append_deep(
      graph_format_copy_loop, 99U, 0x08807fa0U,
      "graph_cpu_branch_format_copy_jump");
  graph_deep = append_deep(
      graph_deep, 100U, 0x0880ba60U,
      "graph_cpu_branch_taken_emit_branch");
  graph_deep = append_deep(
      graph_deep, 100U, 0x0881b768U,
      "graph_cpu_branch_taken_emit_return");
  graph_deep = append_deep(
      graph_deep, 101U, 0x08813948U,
      "graph_cpu_branch_nested_followup_body");
  graph_deep = append_deep(
      graph_deep, 101U, 0x088156e0U,
      "graph_cpu_branch_nested_followup_error");
  graph_deep = append_deep(
      graph_deep, 102U, 0x08815d98U,
      "graph_cpu_branch_nested_call_retry");
  check(graph_deep.nodes.size() == 124U,
        "deep append order lost the nested retry node");
  graph_deep = pd::expand_rooted_discovery_owner_backward(
      loaded, catalog, graph_deep, 124U, 0x08815d88U, 102U,
      "graph_cpu_branch_nested_call_expanded_host");
  check(graph_deep.succeeded() &&
            graph_deep.owner_expansions.size() == 4U &&
            graph_deep.owner_expansions.back().owner_word_offset == 1U,
        "0x08815d88 did not expand the nested call owner: " +
            graph_deep.diagnostic);
  graph_deep = append_deep(
      graph_deep, 103U, 0x08818770U,
      "graph_cpu_branch_nested_return_mode");
  graph_deep = append_deep(
      graph_deep, 103U, 0x088187b4U,
      "graph_cpu_branch_nested_return_value");

  const auto graph_mask_zero_fill =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_deep, 104U,
          deep_candidate(graph_deep, 104U, 0x08815bb8U),
          "graph_cpu_branch_mask_zero_fill",
          {{127U, 0x08815bbcU,
            "graph_cpu_branch_mask_zero_fill_body"}});
  check(graph_mask_zero_fill.succeeded() &&
            graph_mask_zero_fill.nodes.size() == 127U,
        "mask zero-fill loop did not bind its self alias: " +
            graph_mask_zero_fill.diagnostic);
  graph_deep = append_deep(
      graph_mask_zero_fill, 105U, 0x08815c9cU,
      "graph_cpu_branch_mask_emit_finish");
  const auto graph_mask_emit_byte =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_deep, 106U,
          deep_candidate(graph_deep, 106U, 0x08815c08U),
          "graph_cpu_branch_mask_emit_byte",
          {{105U, 0x08815c88U,
            "graph_cpu_branch_mask_emit_tail_byte"}});
  check(graph_mask_emit_byte.succeeded() &&
            graph_mask_emit_byte.nodes.size() == 129U,
        "mask byte path did not bind the existing tail: " +
            graph_mask_emit_byte.diagnostic);
  graph_deep = append_deep(
      graph_mask_emit_byte, 107U, 0x08815c38U,
      "graph_cpu_branch_mask_emit_continue_a");
  graph_deep = append_deep(
      graph_deep, 107U, 0x08815c58U,
      "graph_cpu_branch_mask_emit_continue_b");
  graph_deep = append_deep(
      graph_deep, 108U, 0x08805604U,
      "graph_cpu_branch_output_report_halfword");
  graph_deep = append_deep(
      graph_deep, 108U, 0x088059e0U,
      "graph_cpu_branch_output_report_return_leaf");
  graph_deep = append_deep(
      graph_deep, 110U, 0x0880b214U,
      "graph_cpu_branch_output_helper_call");
  graph_deep = append_deep(
      graph_deep, 110U, 0x0880b52cU,
      "graph_cpu_branch_output_helper_positive");
  graph_deep = append_deep(
      graph_deep, 111U, 0x0880b234U,
      "graph_cpu_branch_output_helper_emit");
  graph_deep = append_deep(
      graph_deep, 111U, 0x0880b23cU,
      "graph_cpu_branch_output_helper_format");

  const auto graph_worker_backedge =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_deep, 112U,
          deep_candidate(graph_deep, 112U, 0x0880be28U),
          "graph_cpu_branch_worker_backedge",
          {{93U, 0x0880be14U,
            "graph_cpu_branch_worker_backedge_body"}});
  check(graph_worker_backedge.succeeded() &&
            graph_worker_backedge.nodes.size() == 138U,
        "worker backedge did not bind its existing body: " +
            graph_worker_backedge.diagnostic);
  const auto& worker_backedge =
      std::get<pd::RootedChildBlockPlan>(
          graph_worker_backedge.nodes[137].plan);
  const auto& worker_backedge_alias =
      graph_worker_backedge.existing_aliases.back();
  check(worker_backedge.request.words ==
                std::vector<std::uint32_t>{
                    0x2631ffffU, 0x0621fff9U, 0x2610fffcU} &&
            worker_backedge_alias.source_node_id == 138U &&
            worker_backedge_alias.owner_node_id == 93U &&
            worker_backedge_alias.candidate.pc == 0x0880be14U &&
            worker_backedge_alias.word_offset == 2U,
        "worker backedge lost its decoded -7 target or exact wrapper offset");
  graph_deep = append_deep(
      graph_worker_backedge, 113U, 0x0880be80U,
      "graph_cpu_branch_worker_store");
  graph_deep =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_deep, 113U,
          deep_candidate(graph_deep, 113U, 0x0880bee8U),
          "graph_cpu_branch_worker_jump",
          {{139U, 0x0880be84U,
            "graph_cpu_branch_worker_store_body"}});
  check(graph_deep.succeeded() &&
            graph_deep.nodes.size() == 140U &&
            graph_deep.existing_aliases.back().source_node_id == 140U &&
            graph_deep.existing_aliases.back().owner_node_id == 139U &&
            graph_deep.existing_aliases.back().candidate.pc ==
                0x0880be84U &&
            graph_deep.existing_aliases.back().word_offset == 1U,
        "worker jump did not bind the existing store body: " +
            graph_deep.diagnostic);
  graph_deep = append_deep(
      graph_deep, 114U, 0x0880bf08U,
      "graph_cpu_branch_worker_likely");
  graph_deep = append_deep(
      graph_deep, 114U, 0x0880bf30U,
      "graph_cpu_branch_worker_tail");
  graph_deep = append_deep(
      graph_deep, 115U, 0x0880512cU,
      "graph_cpu_branch_initialized_call_body");
  graph_deep = append_deep(
      graph_deep, 116U, 0x08804d94U,
      "graph_cpu_branch_initialized_finish_body");
  graph_deep = append_deep(
      graph_deep, 116U, 0x088054f4U,
      "graph_cpu_branch_initialized_finish_test");
  graph_deep =
      pd::append_rooted_discovery_child_with_existing_aliases(
          loaded, catalog, graph_deep, 117U,
          deep_candidate(graph_deep, 117U, 0x0880bda4U),
          "graph_cpu_branch_output_loop_dispatch",
          {{74U, 0x0880bcc0U,
            "graph_cpu_branch_output_loop_store_body"}});
  check(graph_deep.succeeded() &&
            graph_deep.nodes.size() == 146U &&
            graph_deep.existing_aliases.back().source_node_id == 146U &&
            graph_deep.existing_aliases.back().owner_node_id == 74U &&
            graph_deep.existing_aliases.back().candidate.pc ==
                0x0880bcc0U,
        "output-loop dispatch did not bind the existing store body: " +
            graph_deep.diagnostic);
  check(graph_deep.nodes.size() == 146U,
        "146-node graph frontier did not retain exact ownership");
  const auto graph_deep_converged =
      pd::resolve_rooted_discovery_existing_entries(
          loaded, catalog, graph_deep,
          {{127U, 88U, 0x08815bc8U},
           {130U, 88U, 0x08815bc8U},
           {131U, 88U, 0x08815bc8U},
           {138U, 94U, 0x0880be34U},
           {139U, 138U, 0x0880be28U}});
  check(graph_deep_converged.succeeded() &&
            graph_deep_converged.nodes.size() == 146U &&
            graph_deep_converged.existing_entry_resolutions.size() == 29U,
        "deep exact-entry convergence did not replay atomically: " +
            graph_deep_converged.diagnostic);
  for (const auto& node : graph_deep_converged.nodes) {
    const auto& edge =
        std::holds_alternative<pd::RootedChildBlockPlan>(node.plan)
            ? std::get<pd::RootedChildBlockPlan>(node.plan)
                  .request.identity.edge
            : std::get<pd::RootedAliasGroupPlan>(node.plan)
                  .shared_request.identity.edge;
    check(edge.size() < 1024U,
          "deep graph retained a recursively growing edge identity");
  }
  for (const auto& alias : graph_deep_converged.existing_aliases) {
    check(alias.identity.edge.size() < 1024U,
          "deep graph retained a recursively growing alias identity");
  }
  for (const auto& expansion : graph_deep_converged.owner_expansions) {
    check(expansion.shared_plan.request.identity.edge.size() < 1024U,
          "deep graph retained a recursively growing expansion identity");
  }
  const auto successor_bindings =
      pd::plan_rooted_discovery_successor_bindings(
          loaded, catalog, graph_deep_converged);
  std::size_t expected_successor_bindings =
      graph_deep_converged.nodes.size() +
      graph_deep_converged.existing_aliases.size() +
      graph_deep_converged.existing_entry_resolutions.size() +
      graph_deep_converged.owner_expansions.size();
  for (const auto& node : graph_deep_converged.nodes) {
    if (const auto* group =
            std::get_if<pd::RootedAliasGroupPlan>(&node.plan)) {
      expected_successor_bindings += group->entries.size() - 1U;
    }
  }
  for (const auto& expansion : graph_deep_converged.owner_expansions) {
    expected_successor_bindings += expansion.interior_aliases.size();
  }
  check(successor_bindings.succeeded() &&
            successor_bindings.entries.size() ==
                expected_successor_bindings,
        "deep graph did not account for every consumed successor edge: " +
            successor_bindings.diagnostic);
  const auto successor_at =
      [&](const std::uint32_t source_node_id,
          const std::uint32_t pc)
      -> const pd::RootedSuccessorBindingPlanEntry& {
    const auto found = std::find_if(
        successor_bindings.entries.begin(),
        successor_bindings.entries.end(),
        [source_node_id, pc](
            const pd::RootedSuccessorBindingPlanEntry& entry) {
          return entry.source_node_id == source_node_id &&
                 entry.candidate.pc == pc;
        });
    check(found != successor_bindings.entries.end(),
          "successor plan lost an exact consumed edge");
    return *found;
  };
  const auto& worker_body_successor =
      successor_at(138U, 0x0880be14U);
  const auto& worker_store_successor =
      successor_at(140U, 0x0880be84U);
  const auto& output_store_successor =
      successor_at(146U, 0x0880bcc0U);
  const auto& worker_convergence =
      successor_at(139U, 0x0880be28U);
  const auto& expanded_sltu_source =
      successor_at(16U, 0x08804050U);
  const auto& expanded_sltu_entry =
      successor_at(21U, 0x08804040U);
  check(worker_body_successor.target_owner_node_id == 93U &&
            worker_body_successor.target_word_offset == 2U &&
            worker_store_successor.target_owner_node_id == 139U &&
            worker_store_successor.target_word_offset == 1U &&
            output_store_successor.target_owner_node_id == 74U &&
            worker_convergence.target_owner_node_id == 138U &&
            worker_body_successor.source_identity.edge ==
                worker_body_successor.candidate
                    .parent_edge_provenance &&
            worker_store_successor.target_identity.edge ==
                std::get<pd::RootedChildBlockPlan>(
                    graph_deep_converged.nodes[138].plan)
                    .request.identity.edge &&
            expanded_sltu_source.source_identity.edge ==
                graph_deep_converged.owner_expansions[0]
                    .shared_plan.request.identity.edge &&
            expanded_sltu_source.source_identity.edge !=
                std::get<pd::RootedChildBlockPlan>(
                    graph_deep_converged.nodes[15].plan)
                    .request.identity.edge &&
            expanded_sltu_entry.target_owner_node_id == 16U &&
            expanded_sltu_entry.target_word_offset == 0U &&
            expanded_sltu_entry.target_identity.edge ==
                graph_deep_converged.owner_expansions[0]
                    .shared_plan.request.identity.edge,
        "successor plan lost alias, convergence, offset, or identity "
        "evidence");
  const auto compiled_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, graph_deep_converged);
  check(compiled_program.succeeded() &&
            compiled_program.artifacts.size() ==
                graph_deep_converged.nodes.size() + 1U,
        "deep graph did not produce one compiled artifact per owner: " +
            compiled_program.diagnostic);
  std::size_t compiled_entry_count = 0U;
  std::uint32_t expected_implementation_id = 1U;
  std::vector<std::string> compiled_artifact_sources;
  compiled_artifact_sources.reserve(compiled_program.artifacts.size());
  for (std::size_t artifact_index = 0U;
       artifact_index < compiled_program.artifacts.size();
       ++artifact_index) {
    const auto& artifact =
        compiled_program.artifacts[artifact_index];
    check(artifact.owner_node_id == artifact_index &&
              !artifact.entries.empty(),
          "compiled artifact order or wrapper coverage drifted");
    for (const auto& entry : artifact.entries) {
      check(entry.implementation_id ==
                expected_implementation_id++ &&
                entry.pc ==
                    artifact.shared_request.base_pc +
                        entry.word_offset * 4U,
            "compiled wrapper ID or shared-body offset is unstable");
      ++compiled_entry_count;
    }
    std::vector<pr::CMainSharedEntry> shared_entries;
    shared_entries.reserve(artifact.entries.size());
    for (const auto& entry : artifact.entries) {
      shared_entries.push_back({entry.pc, entry.symbol_stem});
    }
    const auto emitted = pr::emit_main_shared_block_c(
        artifact.shared_request, std::move(shared_entries));
    check(emitted.succeeded(),
          "compiled graph artifact did not emit its shared C body: " +
              artifact.artifact_id + ": " + emitted.diagnostic.message);
    for (const auto& entry : artifact.entries) {
      check(emitted.source.find(
                "int psprecomp_generated_" + entry.symbol_stem + "(") !=
                std::string::npos,
            "compiled graph artifact lost a planned wrapper symbol");
    }
    compiled_artifact_sources.push_back(emitted.source);
  }
  check(compiled_entry_count == expected_implementation_id - 1U &&
            compiled_program.artifacts[16].shared_request.base_pc ==
                0x08804040U &&
            compiled_program.artifacts[16].entries.size() >= 2U &&
            compiled_program.artifacts[75].shared_request.base_pc ==
                0x0880bcfcU,
        "compiled expanded owners lost their final shared hosts");
  std::size_t expected_compiled_successors = 0U;
  for (const auto& binding : successor_bindings.entries) {
    expected_compiled_successors +=
        compiled_program.artifacts[binding.source_node_id]
            .entries.size();
  }
  const auto grouped_successor_count = static_cast<std::size_t>(
      std::count_if(
      compiled_program.successors.begin(),
      compiled_program.successors.end(),
      [](const pd::RootedCompiledSuccessorPlan& successor) {
        return successor.kind ==
                   pd::RootedCompiledSuccessorKind::Static &&
               successor.source_node_id == 2U &&
               successor.target_owner_node_id == 3U &&
               successor.candidate.pc == 0x08804114U;
      }));
  const auto static_compiled_successors =
      static_cast<std::size_t>(std::count_if(
          compiled_program.successors.begin(),
          compiled_program.successors.end(),
          [](const pd::RootedCompiledSuccessorPlan& successor) {
            return successor.kind ==
                   pd::RootedCompiledSuccessorKind::Static;
          }));
  const auto first_return_indirects =
      static_cast<std::size_t>(std::count_if(
          compiled_program.successors.begin(),
          compiled_program.successors.end(),
          [](const pd::RootedCompiledSuccessorPlan& successor) {
            return successor.kind ==
                       pd::RootedCompiledSuccessorKind::IndirectJump &&
                   successor.source_node_id == 8U &&
                   successor.target_register ==
                       std::optional<std::uint8_t>(
                           std::uint8_t{31U});
          }));
  check(static_compiled_successors ==
                expected_compiled_successors &&
            grouped_successor_count ==
                compiled_program.artifacts[2].entries.size() &&
            first_return_indirects ==
                compiled_program.artifacts[8].entries.size() *
                    compiled_entry_count,
        "compiled successor map did not expand static or indirect "
        "source wrappers");
  const auto repeated_compiled_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, graph_deep_converged);
  check(repeated_compiled_program.succeeded() &&
            repeated_compiled_program.artifacts.size() ==
                compiled_program.artifacts.size() &&
            repeated_compiled_program.successors.size() ==
                compiled_program.successors.size(),
        "compiled-program planning is not repeatable");
  for (std::size_t index = 0U;
       index < compiled_program.artifacts.size(); ++index) {
    const auto& first = compiled_program.artifacts[index];
    const auto& second =
        repeated_compiled_program.artifacts[index];
    check(first.owner_node_id == second.owner_node_id &&
              first.artifact_id == second.artifact_id &&
              first.shared_request.base_pc ==
                  second.shared_request.base_pc &&
              first.shared_request.identity.edge ==
                  second.shared_request.identity.edge &&
              first.entries.size() == second.entries.size(),
          "compiled artifact planning depends on replay allocation order");
    for (std::size_t entry_index = 0U;
         entry_index < first.entries.size(); ++entry_index) {
      const auto& left = first.entries[entry_index];
      const auto& right = second.entries[entry_index];
      check(left.implementation_id == right.implementation_id &&
                left.pc == right.pc &&
                left.word_offset == right.word_offset &&
                left.symbol_stem == right.symbol_stem,
            "compiled wrapper planning is nondeterministic");
    }
    std::vector<pr::CMainSharedEntry> repeated_entries;
    repeated_entries.reserve(second.entries.size());
    for (const auto& entry : second.entries) {
      repeated_entries.push_back({entry.pc, entry.symbol_stem});
    }
    const auto repeated_source = pr::emit_main_shared_block_c(
        second.shared_request, std::move(repeated_entries));
    check(repeated_source.succeeded() &&
              repeated_source.source == compiled_artifact_sources[index],
          "compiled graph artifact emission is not byte deterministic");
  }
  for (std::size_t index = 0U;
       index < compiled_program.successors.size(); ++index) {
    const auto& first = compiled_program.successors[index];
    const auto& second =
        repeated_compiled_program.successors[index];
    check(first.source_implementation_id ==
                  second.source_implementation_id &&
              first.target_implementation_id ==
                  second.target_implementation_id &&
              first.source_node_id == second.source_node_id &&
              first.target_owner_node_id ==
                  second.target_owner_node_id &&
              first.candidate.pc == second.candidate.pc &&
              first.kind == second.kind &&
              first.target_register == second.target_register,
          "compiled successor IDs are nondeterministic");
  }
  const auto emitted_program =
      pd::emit_rooted_compiled_program_c(
          compiled_program, "cpu_branch_rooted_program");
  const auto repeated_emitted_program =
      pd::emit_rooted_compiled_program_c(
          compiled_program, "cpu_branch_rooted_program");
  check(
      emitted_program.succeeded() &&
          emitted_program.source == repeated_emitted_program.source &&
          emitted_program.source.find(
              "psprecomp_generated_cpu_branch_rooted_program_manifest") !=
              std::string::npos &&
          emitted_program.source.find(
              "psprecomp_generated_cpu_branch_rooted_program_invoke") !=
              std::string::npos &&
          emitted_program.source.find(
              "psprecomp_generated_cpu_branch_rooted_program_successors") !=
              std::string::npos &&
          emitted_program.source.find(
              "psprecomp_cpu_branch_rooted_program_artifact_146_entries") !=
              std::string::npos &&
          emitted_program.source.find(
              "case UINT32_C(" +
              std::to_string(compiled_entry_count) + "):") !=
              std::string::npos,
      "complete rooted graph did not emit one deterministic C program: " +
          emitted_program.diagnostic.message);
  const auto expect_program_emit_rejection =
      [&](const pd::RootedCompiledProgramPlan& mutated,
          const std::string& diagnostic_fragment) {
        const auto rejected =
            pd::emit_rooted_compiled_program_c(
                mutated, "cpu_branch_rooted_program");
        check(!rejected.succeeded() &&
                  rejected.status == pr::CEmitStatus::InvalidRequest &&
                  rejected.source.empty() &&
                  rejected.diagnostic.message.find(diagnostic_fragment) !=
                      std::string::npos,
              "mutated compiled program did not reject atomically");
      };
  {
    auto mutated = compiled_program;
    mutated.artifacts[0].owner_node_id = 1U;
    expect_program_emit_rejection(mutated, "owner");
  }
  {
    auto mutated = compiled_program;
    mutated.artifacts[0].artifact_id.push_back('x');
    expect_program_emit_rejection(mutated, "identity");
  }
  {
    auto mutated = compiled_program;
    mutated.artifacts[0].entries[0].implementation_id = 0U;
    expect_program_emit_rejection(mutated, "wrapper ID");
  }
  {
    auto mutated = compiled_program;
    mutated.artifacts[16].entries[0].word_offset += 1U;
    expect_program_emit_rejection(mutated, "geometry");
  }
  {
    auto mutated = compiled_program;
    mutated.artifacts[1].entries[0].symbol_stem =
        mutated.artifacts[0].entries[0].symbol_stem;
    expect_program_emit_rejection(mutated, "symbol");
  }
  {
    auto mutated = compiled_program;
    mutated.successors[0].target_implementation_id = 0U;
    expect_program_emit_rejection(mutated, "absent implementation");
  }
  {
    auto mutated = compiled_program;
    std::swap(mutated.successors[0], mutated.successors[1]);
    expect_program_emit_rejection(mutated, "noncanonical");
  }
  {
    auto mutated = compiled_program;
    mutated.successors[0].target_owner_node_id =
        mutated.successors[0].target_owner_node_id == 0U ? 1U : 0U;
    expect_program_emit_rejection(mutated, "owner or target");
  }
  {
    auto mutated = compiled_program;
    const auto dynamic = std::find_if(
        mutated.successors.begin(), mutated.successors.end(),
        [](const pd::RootedCompiledSuccessorPlan& successor) {
          return successor.kind !=
                 pd::RootedCompiledSuccessorKind::Static;
        });
    check(dynamic != mutated.successors.end(),
          "compiled graph unexpectedly has no indirect successor");
    dynamic->target_register.reset();
    expect_program_emit_rejection(mutated, "frontier or kind");
  }
  {
    auto mutated = compiled_program;
    const auto dynamic = std::find_if(
        mutated.successors.begin(), mutated.successors.end(),
        [](const pd::RootedCompiledSuccessorPlan& successor) {
          return successor.kind !=
                 pd::RootedCompiledSuccessorKind::Static;
        });
    check(dynamic != mutated.successors.end(),
          "compiled graph unexpectedly has no indirect successor");
    dynamic->kind = pd::RootedCompiledSuccessorKind::Static;
    expect_program_emit_rejection(mutated, "frontier or kind");
  }
  const auto deep_worklist_step =
      pd::advance_rooted_discovery_worklist(
          loaded, catalog, graph_deep_converged,
          "auto_cpu_branch_deep");
  const auto repeated_deep_worklist_step =
      pd::advance_rooted_discovery_worklist(
          loaded, catalog, graph_deep_converged,
          "auto_cpu_branch_deep");
  check(
      deep_worklist_step.status ==
              repeated_deep_worklist_step.status &&
          deep_worklist_step.source_node_id ==
              repeated_deep_worklist_step.source_node_id &&
          deep_worklist_step.candidate_pc ==
              repeated_deep_worklist_step.candidate_pc &&
          deep_worklist_step.advanced() &&
          deep_worklist_step.source_node_id == 118U &&
          deep_worklist_step.candidate_pc ==
              std::optional<std::uint32_t>(0x08807f54U) &&
          deep_worklist_step.graph.nodes.size() ==
              graph_deep_converged.nodes.size() + 1U &&
          deep_worklist_step.graph.existing_aliases.size() >
              graph_deep_converged.existing_aliases.size() &&
          deep_worklist_step.graph.existing_aliases.back()
                  .transaction_node_id == 147U &&
          deep_worklist_step.graph.existing_aliases.back()
                  .owner_node_id == 147U &&
          repeated_deep_worklist_step.graph.nodes.size() ==
              deep_worklist_step.graph.nodes.size() &&
          repeated_deep_worklist_step.graph.existing_aliases.size() ==
              deep_worklist_step.graph.existing_aliases.size(),
      "deep rooted worklist action is not deterministic: " +
          deep_worklist_step.diagnostic);
  const auto& deep_worklist_parent_queue = std::visit(
      [](const auto& plan)
          -> const std::vector<pd::RootedQueueCandidate>& {
        return plan.queue_candidates;
      },
      graph_deep_converged.nodes[117].plan);
  const auto deep_worklist_candidate = std::find_if(
      deep_worklist_parent_queue.begin(),
      deep_worklist_parent_queue.end(),
      [](const pd::RootedQueueCandidate& candidate) {
        return candidate.pc == 0x08807f54U;
      });
  check(deep_worklist_candidate !=
            deep_worklist_parent_queue.end(),
        "deep worklist parent lost the captured-owner candidate");
  std::vector<pd::RootedIncomingAliasSymbolBinding>
      exact_incoming_bindings;
  for (const auto& alias :
       deep_worklist_step.graph.existing_aliases) {
    if (alias.transaction_node_id != 147U) continue;
    exact_incoming_bindings.push_back(
        {alias.source_node_id, alias.candidate.pc,
         alias.identity.symbol_stem});
  }
  const auto& automatic_incoming_child =
      std::get<pd::RootedChildBlockPlan>(
          deep_worklist_step.graph.nodes.back().plan);
  const auto explicit_incoming =
      pd::append_rooted_discovery_child_with_incoming_aliases(
          loaded, catalog, graph_deep_converged, 118U,
          *deep_worklist_candidate,
          automatic_incoming_child.request.identity.symbol_stem,
          exact_incoming_bindings);
  check(explicit_incoming.succeeded() &&
            explicit_incoming.nodes.size() ==
                deep_worklist_step.graph.nodes.size() &&
            explicit_incoming.existing_aliases.size() ==
                deep_worklist_step.graph.existing_aliases.size(),
        "explicit incoming-alias transaction diverged from the worklist: " +
            explicit_incoming.diagnostic);
  const auto batch_eight =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, deep_worklist_step.graph,
          "auto_cpu_branch_batch", 8U);
  const auto repeated_batch_eight =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, deep_worklist_step.graph,
          "auto_cpu_branch_batch", 8U);
  const auto batch_four =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, deep_worklist_step.graph,
          "auto_cpu_branch_batch", 4U);
  const auto resumed_batch_four =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, batch_four.graph,
          "auto_cpu_branch_batch", 4U);
  const std::vector<std::uint32_t> expected_batch_sources{
      120U, 122U, 122U, 123U, 123U, 124U, 125U, 125U};
  const std::vector<std::uint32_t> expected_batch_pcs{
      0x0880ba68U, 0x08813570U, 0x0881396cU, 0x088156e8U,
      0x08815728U, 0x08815da0U, 0x0881877cU, 0x0881886cU};
  const auto exact_batch_trace =
      [&](const std::vector<pd::RootedWorklistAction>& actions,
          const std::size_t begin) {
        if (actions.size() + begin >
            expected_batch_sources.size()) {
          return false;
        }
        for (std::size_t index = 0U; index < actions.size();
             ++index) {
          if (actions[index].source_node_id !=
                  expected_batch_sources[begin + index] ||
              actions[index].candidate_pc !=
                  expected_batch_pcs[begin + index] ||
              actions[index].diagnostic.empty()) {
            return false;
          }
        }
        return true;
      };
  check(
      batch_eight.status ==
              pd::RootedWorklistRunStatus::BudgetExhausted &&
          batch_eight.stopped_cleanly() &&
          batch_eight.graph.succeeded() &&
          batch_eight.graph.nodes.size() == 155U &&
          batch_eight.actions.size() == 8U &&
          exact_batch_trace(batch_eight.actions, 0U) &&
          repeated_batch_eight.status == batch_eight.status &&
          repeated_batch_eight.graph.nodes.size() ==
              batch_eight.graph.nodes.size() &&
          exact_batch_trace(repeated_batch_eight.actions, 0U) &&
          batch_four.status ==
              pd::RootedWorklistRunStatus::BudgetExhausted &&
          batch_four.graph.nodes.size() == 151U &&
          exact_batch_trace(batch_four.actions, 0U) &&
          resumed_batch_four.status ==
              pd::RootedWorklistRunStatus::BudgetExhausted &&
          resumed_batch_four.graph.nodes.size() ==
              batch_eight.graph.nodes.size() &&
          exact_batch_trace(resumed_batch_four.actions, 4U),
      "bounded rooted worklist run is not deterministic or resumable: " +
          batch_eight.diagnostic);
  const auto batch_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, batch_eight.graph);
  const auto resumed_batch_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, resumed_batch_four.graph);
  const auto batch_source =
      pd::emit_rooted_compiled_program_c(
          batch_program, "cpu_branch_batch_program");
  const auto resumed_batch_source =
      pd::emit_rooted_compiled_program_c(
          resumed_batch_program, "cpu_branch_batch_program");
  check(batch_program.succeeded() &&
            resumed_batch_program.succeeded() &&
            batch_source.succeeded() &&
            resumed_batch_source.succeeded() &&
            batch_source.source == resumed_batch_source.source,
        "resumed rooted worklist graph changed compiled output");

  // --- Incremental traversal equivalence --------------------------------
  // run_rooted_discovery_worklist now replays the supplied graph exactly
  // once at entry and then iterates a live GraphReplayState directly
  // instead of re-replaying the whole graph before every action. Prove
  // that incremental path is exactly equivalent to threading
  // advance_rooted_discovery_worklist one action at a time (which still
  // replays on every call): same status, same node-for-node graph
  // structure (verified through byte-identical compiled C, the strongest
  // equality check this API exposes), and the exact same
  // diagnostic-for-diagnostic action trace.
  constexpr std::size_t kEquivalenceBudget = 96U;
  constexpr const char* kEquivalencePrefix = "auto_cpu_branch_equivalence";
  const auto incremental_equivalence_run =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, graph_deep_converged, kEquivalencePrefix,
          kEquivalenceBudget);
  auto manual_equivalence_graph = graph_deep_converged;
  std::vector<pd::RootedWorklistAction> manual_equivalence_actions;
  auto manual_equivalence_status =
      pd::RootedWorklistRunStatus::BudgetExhausted;
  for (std::size_t action = 0U; action < kEquivalenceBudget; ++action) {
    auto step = pd::advance_rooted_discovery_worklist(
        loaded, catalog, manual_equivalence_graph, kEquivalencePrefix);
    if (step.status == pd::RootedWorklistAdvanceStatus::Advanced) {
      check(step.candidate_pc.has_value() && step.graph.succeeded(),
            "manual advance reference produced an incomplete action");
      manual_equivalence_actions.push_back(
          {step.source_node_id, *step.candidate_pc,
           std::move(step.diagnostic)});
      manual_equivalence_graph = std::move(step.graph);
      continue;
    }
    if (step.status == pd::RootedWorklistAdvanceStatus::Complete) {
      manual_equivalence_status = pd::RootedWorklistRunStatus::Complete;
      manual_equivalence_graph = std::move(step.graph);
      break;
    }
    if (step.status ==
        pd::RootedWorklistAdvanceStatus::RequiresPolicy) {
      manual_equivalence_status =
          pd::RootedWorklistRunStatus::RequiresPolicy;
      break;
    }
    check(false,
          "manual advance reference hit an invalid status while proving "
          "worklist equivalence: " + step.diagnostic);
  }
  const auto exact_action_trace_equal =
      [](const std::vector<pd::RootedWorklistAction>& left,
         const std::vector<pd::RootedWorklistAction>& right) {
        if (left.size() != right.size()) return false;
        for (std::size_t index = 0U; index < left.size(); ++index) {
          if (left[index].source_node_id !=
                  right[index].source_node_id ||
              left[index].candidate_pc != right[index].candidate_pc ||
              left[index].diagnostic != right[index].diagnostic) {
            return false;
          }
        }
        return true;
      };
  const auto incremental_equivalence_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, incremental_equivalence_run.graph);
  const auto manual_equivalence_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, manual_equivalence_graph);
  const auto incremental_equivalence_source =
      pd::emit_rooted_compiled_program_c(
          incremental_equivalence_program,
          "cpu_branch_equivalence_program");
  const auto manual_equivalence_source =
      pd::emit_rooted_compiled_program_c(
          manual_equivalence_program, "cpu_branch_equivalence_program");
  check(
      incremental_equivalence_run.status ==
              pd::RootedWorklistRunStatus::BudgetExhausted &&
          incremental_equivalence_run.status ==
              manual_equivalence_status &&
          incremental_equivalence_run.graph.nodes.size() ==
              manual_equivalence_graph.nodes.size() &&
          incremental_equivalence_run.graph.existing_aliases.size() ==
              manual_equivalence_graph.existing_aliases.size() &&
          incremental_equivalence_run.graph.owner_expansions.size() ==
              manual_equivalence_graph.owner_expansions.size() &&
          incremental_equivalence_run.graph
                  .existing_entry_resolutions.size() ==
              manual_equivalence_graph.existing_entry_resolutions.size() &&
          exact_action_trace_equal(incremental_equivalence_run.actions,
                                    manual_equivalence_actions) &&
          incremental_equivalence_program.succeeded() &&
          manual_equivalence_program.succeeded() &&
          incremental_equivalence_source.succeeded() &&
          manual_equivalence_source.succeeded() &&
          incremental_equivalence_source.source ==
              manual_equivalence_source.source,
      "incremental rooted worklist run diverged from the manual "
      "one-action-at-a-time reference: " +
          incremental_equivalence_run.diagnostic);

  // Repeat determinism: two independent incremental runs from the exact
  // same supplied graph must reach the same status, node count, action
  // trace, and compiled output.
  const auto repeated_equivalence_run =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, graph_deep_converged, kEquivalencePrefix,
          kEquivalenceBudget);
  check(
      repeated_equivalence_run.status ==
              incremental_equivalence_run.status &&
          repeated_equivalence_run.graph.nodes.size() ==
              incremental_equivalence_run.graph.nodes.size() &&
          exact_action_trace_equal(
              repeated_equivalence_run.actions,
              incremental_equivalence_run.actions),
      "repeated incremental rooted worklist run is not deterministic: " +
          repeated_equivalence_run.diagnostic);

  // Split-then-resume equivalence at the new depth: 60 actions followed by
  // a resumed 36 actions must reach byte-identical compiled output and the
  // same combined action trace as one direct 96-action run.
  constexpr std::size_t kEquivalenceSplitFirst = 60U;
  constexpr std::size_t kEquivalenceSplitSecond =
      kEquivalenceBudget - kEquivalenceSplitFirst;
  const auto split_first_run = pd::run_rooted_discovery_worklist(
      loaded, catalog, graph_deep_converged, kEquivalencePrefix,
      kEquivalenceSplitFirst);
  const auto split_resumed_run = pd::run_rooted_discovery_worklist(
      loaded, catalog, split_first_run.graph, kEquivalencePrefix,
      kEquivalenceSplitSecond);
  check(split_first_run.status ==
                pd::RootedWorklistRunStatus::BudgetExhausted &&
            split_first_run.actions.size() == kEquivalenceSplitFirst &&
            split_resumed_run.status ==
                pd::RootedWorklistRunStatus::BudgetExhausted &&
            split_resumed_run.actions.size() == kEquivalenceSplitSecond &&
            split_resumed_run.graph.nodes.size() ==
                incremental_equivalence_run.graph.nodes.size(),
        "split-then-resume incremental rooted worklist run diverged in "
        "shape: " + split_resumed_run.diagnostic);
  std::vector<pd::RootedWorklistAction> split_combined_actions =
      split_first_run.actions;
  split_combined_actions.insert(
      split_combined_actions.end(), split_resumed_run.actions.begin(),
      split_resumed_run.actions.end());
  const auto split_resumed_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, split_resumed_run.graph);
  const auto split_resumed_source = pd::emit_rooted_compiled_program_c(
      split_resumed_program, "cpu_branch_equivalence_program");
  check(
      exact_action_trace_equal(split_combined_actions,
                                incremental_equivalence_run.actions) &&
          split_resumed_program.succeeded() &&
          split_resumed_source.succeeded() &&
          split_resumed_source.source ==
              incremental_equivalence_source.source,
      "split-then-resume incremental rooted worklist run changed compiled "
      "output relative to one direct run");

  // --- Deep suffix-group existing-owner boundary ------------------------
  // The committed 146-node checkpoint previously stopped after 2,109
  // actions at this exact source/candidate because a complete sibling group
  // had no evidence-complete existing/incoming-alias transaction.  Keep the
  // prefix as a replayable probe, then prove the next one-action reference
  // and the incremental driver take the same atomic group action.
  constexpr std::size_t kDeepGroupPrefixActions = 2108U;
  constexpr const char* kDeepGroupPrefix = "auto_cpu_branch_deep_group";
  const auto deep_group_prefix = pd::run_rooted_discovery_worklist(
      loaded, catalog, graph_deep_converged, kDeepGroupPrefix,
      kDeepGroupPrefixActions);
  const auto deep_group_step = pd::advance_rooted_discovery_worklist(
      loaded, catalog, deep_group_prefix.graph, kDeepGroupPrefix);
  const auto deep_group_incremental = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_group_prefix.graph, kDeepGroupPrefix, 1U);
  const auto repeated_deep_group_incremental =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, deep_group_prefix.graph, kDeepGroupPrefix, 1U);
  check(deep_group_prefix.status ==
                pd::RootedWorklistRunStatus::BudgetExhausted &&
            deep_group_prefix.actions.size() == kDeepGroupPrefixActions &&
            deep_group_step.advanced() &&
            deep_group_step.source_node_id == 1591U &&
            deep_group_step.candidate_pc ==
                std::optional<std::uint32_t>(0x088079e8U) &&
            deep_group_incremental.status ==
                pd::RootedWorklistRunStatus::BudgetExhausted &&
            deep_group_incremental.actions.size() == 1U &&
            deep_group_incremental.actions[0].source_node_id == 1591U &&
            deep_group_incremental.actions[0].candidate_pc == 0x088079e8U &&
            deep_group_incremental.graph.nodes.size() ==
                deep_group_prefix.graph.nodes.size() + 1U &&
            std::holds_alternative<pd::RootedAliasGroupPlan>(
                deep_group_incremental.graph.nodes.back().plan) &&
            repeated_deep_group_incremental.actions.size() == 1U &&
            repeated_deep_group_incremental.actions[0].diagnostic ==
                deep_group_incremental.actions[0].diagnostic,
        "deep suffix-group existing-owner boundary did not cross "
        "deterministically: " + deep_group_step.diagnostic);
  const auto deep_group_transaction_id = static_cast<std::uint32_t>(
      deep_group_incremental.graph.nodes.size());
  std::vector<pd::RootedExistingAliasSymbolBinding>
      deep_group_outgoing_bindings;
  std::vector<pd::RootedIncomingAliasSymbolBinding>
      deep_group_incoming_bindings;
  for (const auto& alias : deep_group_incremental.graph.existing_aliases) {
    if (alias.transaction_node_id != deep_group_transaction_id) continue;
    if (alias.source_node_id == deep_group_transaction_id) {
      deep_group_outgoing_bindings.push_back(
          {alias.owner_node_id, alias.candidate.pc,
           alias.identity.symbol_stem});
    } else if (alias.owner_node_id == deep_group_transaction_id) {
      deep_group_incoming_bindings.push_back(
          {alias.source_node_id, alias.candidate.pc,
           alias.identity.symbol_stem});
    }
  }
  const auto& deep_group_plan = std::get<pd::RootedAliasGroupPlan>(
      deep_group_incremental.graph.nodes.back().plan);
  const auto explicit_deep_group =
      pd::append_rooted_discovery_alias_group_with_aliases(
          loaded, catalog, deep_group_prefix.graph, 1591U,
          deep_group_plan.shared_request.identity.symbol_stem,
          {{deep_group_plan.entries[0].candidate.pc,
            deep_group_plan.entries[0].identity.symbol_stem},
           {deep_group_plan.entries[1].candidate.pc,
            deep_group_plan.entries[1].identity.symbol_stem}},
          deep_group_outgoing_bindings, deep_group_incoming_bindings);
  check(!deep_group_outgoing_bindings.empty() &&
            explicit_deep_group.succeeded() &&
            explicit_deep_group.existing_aliases.size() ==
                deep_group_incremental.graph.existing_aliases.size(),
        "deep suffix-group transaction did not retain complete ownership "
        "aliases: " + explicit_deep_group.diagnostic);
  auto missing_deep_group_outgoing = deep_group_outgoing_bindings;
  missing_deep_group_outgoing.pop_back();
  const auto missing_deep_group_rejected =
      pd::append_rooted_discovery_alias_group_with_aliases(
          loaded, catalog, deep_group_prefix.graph, 1591U,
          "auto_cpu_branch_deep_group_missing",
          {{deep_group_plan.entries[0].candidate.pc,
            "auto_cpu_branch_deep_group_missing_low"},
           {deep_group_plan.entries[1].candidate.pc,
            "auto_cpu_branch_deep_group_missing_high"}},
          std::move(missing_deep_group_outgoing),
          deep_group_incoming_bindings);
  auto mutated_deep_group_graph = deep_group_incremental.graph;
  mutated_deep_group_graph.existing_aliases.back().word_offset ^= 1U;
  const auto mutated_deep_group_rejected =
      pd::advance_rooted_discovery_worklist(
          loaded, catalog, mutated_deep_group_graph, kDeepGroupPrefix);
  check(!missing_deep_group_rejected.succeeded() &&
            missing_deep_group_rejected.nodes.empty() &&
            mutated_deep_group_rejected.status ==
                pd::RootedWorklistAdvanceStatus::InvalidGraph &&
            mutated_deep_group_rejected.graph.nodes.empty(),
        "deep suffix-group alias evidence was not fail-closed and atomic");
  const auto deep_group_direct_two = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_group_prefix.graph, kDeepGroupPrefix, 2U);
  const auto deep_group_split_first = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_group_prefix.graph, kDeepGroupPrefix, 1U);
  const auto deep_group_split_resume = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_group_split_first.graph, kDeepGroupPrefix, 1U);
  check(deep_group_direct_two.actions.size() == 2U &&
            deep_group_split_first.actions.size() == 1U &&
            deep_group_split_resume.actions.size() == 1U &&
            deep_group_split_first.actions[0].source_node_id == 1591U &&
            deep_group_split_first.actions[0].candidate_pc == 0x088079e8U &&
            deep_group_direct_two.actions[0].diagnostic ==
                deep_group_split_first.actions[0].diagnostic &&
            deep_group_direct_two.actions[1].diagnostic ==
                deep_group_split_resume.actions[0].diagnostic &&
            deep_group_split_resume.graph.nodes.size() ==
                deep_group_direct_two.graph.nodes.size(),
        "deep suffix-group split-then-resume did not cross the boundary");

  // The next frozen continuation reaches the formerly unsupported general
  // Main block.  Exact LWL, LWR, SWL, and SWR lowering now admits the whole
  // unaligned word-copy idiom at 0x08807e6c..0x08807e7c, so the
  // terminal-bounded candidate window at 0x08807e5c is accepted rather than
  // refused.  Two things are pinned here: the bounded six-action crossing
  // stays deterministic under repeat and split/resume, and the unbounded
  // continuation from the same checkpoint reaches executed static completion.
  constexpr std::size_t kDeepCrossingActions = 6U;
  constexpr std::size_t kDeepCompletionBudget = 4000U;
  constexpr std::size_t kDeepCompletionActions = 840U;
  // The same closure measured in one run from the committed 146-node
  // checkpoint: 2,108 prefix actions plus the one incremental action plus the
  // 840 continued actions.
  constexpr std::size_t kDeepCheckpointBudget = 6000U;
  constexpr std::size_t kDeepCheckpointActions =
      kDeepGroupPrefixActions + 1U + kDeepCompletionActions;
  constexpr std::size_t kDeepCrossingNodes = 1639U;
  constexpr std::size_t kDeepCompletionNodes = 2187U;
  constexpr std::uint32_t kDeepLwlInstructionPc = UINT32_C(0x08807e6c);
  constexpr std::uint32_t kDeepLwlWord = UINT32_C(0x88820003);
  constexpr std::uint32_t kDeepLwrInstructionPc = UINT32_C(0x08807e70);
  constexpr std::uint32_t kDeepLwrWord = UINT32_C(0x98820000);
  constexpr std::uint32_t kDeepSwlInstructionPc = UINT32_C(0x08807e78);
  constexpr std::uint32_t kDeepSwlWord = UINT32_C(0xa8620003);
  constexpr std::uint32_t kDeepSwrInstructionPc = UINT32_C(0x08807e7c);
  const auto read_frozen_word = [&loaded](const std::uint32_t address) {
    for (const auto& segment : loaded.segments) {
      if (address < segment.runtime_address) continue;
      const auto offset = static_cast<std::size_t>(
          address - segment.runtime_address);
      if (offset + 4U > segment.bytes.size()) continue;
      return static_cast<std::uint32_t>(segment.bytes[offset]) |
             (static_cast<std::uint32_t>(segment.bytes[offset + 1U]) << 8U) |
             (static_cast<std::uint32_t>(segment.bytes[offset + 2U]) << 16U) |
             (static_cast<std::uint32_t>(segment.bytes[offset + 3U]) << 24U);
    }
    return UINT32_C(0);
  };

  // Bounded crossing: the six actions that previously stopped at LWR, then at
  // SWL, are now all accepted, and stay trace-identical under repeat and a
  // 2+4 split/resume.
  const auto deep_cross_direct = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_group_incremental.graph, kDeepGroupPrefix,
      kDeepCrossingActions);
  const auto deep_cross_repeated = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_group_incremental.graph, kDeepGroupPrefix,
      kDeepCrossingActions);
  const auto deep_cross_split_first = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_group_incremental.graph, kDeepGroupPrefix, 2U);
  const auto deep_cross_split_resume = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_cross_split_first.graph, kDeepGroupPrefix, 4U);
  std::vector<pd::RootedWorklistAction> deep_cross_split_actions =
      deep_cross_split_first.actions;
  deep_cross_split_actions.insert(
      deep_cross_split_actions.end(), deep_cross_split_resume.actions.begin(),
      deep_cross_split_resume.actions.end());
  const auto deep_cross_direct_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, deep_cross_direct.graph);
  const auto deep_cross_split_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, deep_cross_split_resume.graph);
  const auto deep_cross_direct_source = pd::emit_rooted_compiled_program_c(
      deep_cross_direct_program, "cpu_branch_deep_unaligned_crossing");
  const auto deep_cross_split_source = pd::emit_rooted_compiled_program_c(
      deep_cross_split_program, "cpu_branch_deep_unaligned_crossing");
  check(
      read_frozen_word(kDeepLwlInstructionPc) == kDeepLwlWord &&
          read_frozen_word(kDeepLwrInstructionPc) == kDeepLwrWord &&
          read_frozen_word(kDeepSwlInstructionPc) == kDeepSwlWord &&
          deep_cross_direct.status ==
              pd::RootedWorklistRunStatus::BudgetExhausted &&
          deep_cross_direct.graph.succeeded() &&
          deep_cross_direct.actions.size() == kDeepCrossingActions &&
          deep_cross_direct.graph.nodes.size() == kDeepCrossingNodes &&
          deep_cross_repeated.status == deep_cross_direct.status &&
          deep_cross_repeated.graph.nodes.size() ==
              deep_cross_direct.graph.nodes.size() &&
          exact_action_trace_equal(deep_cross_repeated.actions,
                                   deep_cross_direct.actions) &&
          deep_cross_split_first.status ==
              pd::RootedWorklistRunStatus::BudgetExhausted &&
          deep_cross_split_resume.status ==
              pd::RootedWorklistRunStatus::BudgetExhausted &&
          deep_cross_split_actions.size() == kDeepCrossingActions &&
          deep_cross_split_resume.graph.nodes.size() ==
              deep_cross_direct.graph.nodes.size() &&
          exact_action_trace_equal(deep_cross_split_actions,
                                   deep_cross_direct.actions) &&
          deep_cross_direct_source.succeeded() &&
          deep_cross_split_source.succeeded() &&
          deep_cross_direct_source.source == deep_cross_split_source.source,
      "unaligned-idiom crossing was not deterministic: nodes=" +
          std::to_string(deep_cross_direct.graph.nodes.size()) + " actions=" +
          std::to_string(deep_cross_direct.actions.size()) + " swr_word=" +
          std::to_string(read_frozen_word(kDeepSwrInstructionPc)) +
          " diagnostic=" + deep_cross_direct.diagnostic);

  // Executed static completion. This is a measured run, not an inference: the
  // worklist retires every reachable candidate from this checkpoint, reports
  // Complete strictly inside its budget, and a second identical run
  // reproduces its exact action trace, node count, and emitted C.
  const auto deep_complete_direct = pd::run_rooted_discovery_worklist(
      loaded, catalog, deep_group_incremental.graph, kDeepGroupPrefix,
      kDeepCompletionBudget);
  // The same completion reached in one run from the committed 146-node
  // checkpoint, rather than continued from a mid-worklist graph. This is both
  // the stronger completion statement and a path-independence check: the
  // single run must produce exactly the action trace of the 2108 + 1 + 840
  // staged split, the same node count, and byte-identical emitted C.
  const auto deep_complete_from_checkpoint =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, graph_deep_converged, kDeepGroupPrefix,
          kDeepCheckpointBudget);
  std::vector<pd::RootedWorklistAction> deep_staged_actions =
      deep_group_prefix.actions;
  deep_staged_actions.insert(deep_staged_actions.end(),
                             deep_group_incremental.actions.begin(),
                             deep_group_incremental.actions.end());
  deep_staged_actions.insert(deep_staged_actions.end(),
                             deep_complete_direct.actions.begin(),
                             deep_complete_direct.actions.end());
  const auto deep_complete_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, deep_complete_direct.graph);
  const auto deep_checkpoint_program =
      pd::plan_rooted_discovery_compiled_program(
          loaded, catalog, deep_complete_from_checkpoint.graph);
  const auto deep_complete_source = pd::emit_rooted_compiled_program_c(
      deep_complete_program, "cpu_branch_deep_static_completion");
  const auto deep_checkpoint_source = pd::emit_rooted_compiled_program_c(
      deep_checkpoint_program, "cpu_branch_deep_static_completion");
  check(
      deep_complete_direct.status == pd::RootedWorklistRunStatus::Complete &&
          deep_complete_direct.graph.succeeded() &&
          deep_complete_direct.actions.size() == kDeepCompletionActions &&
          deep_complete_direct.graph.nodes.size() == kDeepCompletionNodes &&
          deep_complete_direct.actions.size() < kDeepCompletionBudget &&
          deep_complete_from_checkpoint.status ==
              pd::RootedWorklistRunStatus::Complete &&
          deep_complete_from_checkpoint.graph.succeeded() &&
          deep_complete_from_checkpoint.actions.size() ==
              kDeepCheckpointActions &&
          deep_complete_from_checkpoint.actions.size() <
              kDeepCheckpointBudget &&
          deep_staged_actions.size() == kDeepCheckpointActions &&
          deep_complete_from_checkpoint.graph.nodes.size() ==
              kDeepCompletionNodes &&
          exact_action_trace_equal(deep_complete_from_checkpoint.actions,
                                   deep_staged_actions) &&
          deep_complete_source.succeeded() &&
          deep_checkpoint_source.succeeded() &&
          deep_complete_source.source == deep_checkpoint_source.source,
      "rooted worklist did not reach path-independent static completion: "
      "continued_nodes=" +
          std::to_string(deep_complete_direct.graph.nodes.size()) +
          " continued_actions=" +
          std::to_string(deep_complete_direct.actions.size()) +
          " checkpoint_nodes=" +
          std::to_string(deep_complete_from_checkpoint.graph.nodes.size()) +
          " checkpoint_actions=" +
          std::to_string(deep_complete_from_checkpoint.actions.size()) +
          " staged_actions=" + std::to_string(deep_staged_actions.size()) +
          " diagnostic=" + deep_complete_from_checkpoint.diagnostic);

  // Rejection paths at the new depth: zero budget and a tampered supplied
  // graph must both fail closed at run entry without any accumulated
  // progress.
  const auto zero_budget_equivalence_run =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, graph_deep_converged, kEquivalencePrefix, 0U);
  check(zero_budget_equivalence_run.status ==
                pd::RootedWorklistRunStatus::InvalidRequest &&
            zero_budget_equivalence_run.graph.nodes.empty() &&
            zero_budget_equivalence_run.actions.empty(),
        "zero-budget incremental rooted worklist run did not fail closed");
  auto tampered_equivalence_graph = graph_deep_converged;
  tampered_equivalence_graph.existing_aliases[0].word_offset ^= 1U;
  const auto tampered_equivalence_run =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, tampered_equivalence_graph,
          kEquivalencePrefix, kEquivalenceBudget);
  check(tampered_equivalence_run.status ==
                pd::RootedWorklistRunStatus::InvalidGraph &&
            tampered_equivalence_run.graph.nodes.empty() &&
            tampered_equivalence_run.actions.empty(),
        "tampered supplied graph was not rejected atomically at "
        "incremental rooted worklist run entry");

  const auto zero_batch =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, deep_worklist_step.graph,
          "auto_cpu_branch_batch", 0U);
  check(zero_batch.status ==
                pd::RootedWorklistRunStatus::InvalidRequest &&
            zero_batch.graph.nodes.empty() &&
            zero_batch.actions.empty(),
        "zero-budget rooted worklist run did not fail closed");
  auto missing_incoming_bindings = exact_incoming_bindings;
  missing_incoming_bindings.pop_back();
  const auto missing_incoming_rejected =
      pd::append_rooted_discovery_child_with_incoming_aliases(
          loaded, catalog, graph_deep_converged, 118U,
          *deep_worklist_candidate,
          "auto_cpu_branch_missing_incoming",
          std::move(missing_incoming_bindings));
  check(!missing_incoming_rejected.succeeded() &&
            missing_incoming_rejected.nodes.empty(),
        "incoming-alias transaction accepted incomplete captured entries");
  auto stale_successor_graph = graph_deep_converged;
  stale_successor_graph.existing_entry_resolutions.back()
      .owner_node_id = 0U;
  const auto stale_successor_rejected =
      pd::plan_rooted_discovery_successor_bindings(
          loaded, catalog, stale_successor_graph);
  check(stale_successor_rejected.status ==
                pd::RootedSuccessorBindingPlanStatus::InvalidGraph &&
            stale_successor_rejected.entries.empty(),
        "successor planning accepted a mutated convergence owner");
  const auto stale_worklist_rejected =
      pd::advance_rooted_discovery_worklist(
          loaded, catalog, stale_successor_graph,
          "auto_cpu_branch_stale");
  check(stale_worklist_rejected.status ==
                pd::RootedWorklistAdvanceStatus::InvalidGraph &&
            stale_worklist_rejected.graph.nodes.empty(),
        "rooted worklist accepted a stale convergence graph");
  const auto stale_worklist_run_rejected =
      pd::run_rooted_discovery_worklist(
          loaded, catalog, stale_successor_graph,
          "auto_cpu_branch_stale", 8U);
  check(stale_worklist_run_rejected.status ==
                pd::RootedWorklistRunStatus::InvalidGraph &&
            stale_worklist_run_rejected.graph.nodes.empty() &&
            stale_worklist_run_rejected.actions.empty(),
        "bounded rooted worklist retained partial state from a stale graph");
  const auto reused_resolved_alias =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, cross_sibling_resolved, 6U,
          resolved_alias.candidate,
          "graph_cpu_branch_reused_existing_alias");
  check(reused_resolved_alias.status ==
                pd::RootedDiscoveryGraphStatus::InvalidCandidate &&
            reused_resolved_alias.nodes.empty() &&
            reused_resolved_alias.existing_aliases.empty(),
        "replayed existing-host alias did not consume its source edge");
  auto stale_existing_alias_graph = cross_sibling_resolved;
  stale_existing_alias_graph.existing_aliases[0].word_offset = 2U;
  const auto stale_existing_alias_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, stale_existing_alias_graph, 5U,
          std::get<pd::RootedChildBlockPlan>(
              stale_existing_alias_graph.nodes[4].plan)
              .queue_candidates[0],
          "graph_cpu_branch_after_stale_alias");
  check(stale_existing_alias_rejected.status ==
                pd::RootedDiscoveryGraphStatus::InvalidGraph &&
            stale_existing_alias_rejected.root.request.words.empty() &&
            stale_existing_alias_rejected.nodes.empty() &&
            stale_existing_alias_rejected.existing_aliases.empty(),
        "graph replay accepted mutated existing-host alias authority");

  const auto graph_backedge_first =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_sll_alias, 4U,
          *backedge_candidate, "graph_cpu_branch_backedge_first");
  check(graph_backedge_first.succeeded() &&
            std::get<pd::RootedChildBlockPlan>(
                graph_backedge_first.nodes[4].plan)
                    .queue_candidates.size() == 1U &&
            std::get<pd::RootedChildBlockPlan>(
                graph_backedge_first.nodes[4].plan)
                    .queue_candidates[0]
                    .pc == 0x08804144U,
        "reverse-order cross-sibling probe lost the 0x08804144 edge");
  const auto reverse_cross_sibling_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_backedge_first, 4U,
          *call_host_candidate, "graph_cpu_branch_call_host_second");
  check(reverse_cross_sibling_rejected.status ==
                pd::RootedDiscoveryGraphStatus::OwnershipConflict &&
            reverse_cross_sibling_rejected.root.request.words.empty() &&
            reverse_cross_sibling_rejected.nodes.empty() &&
            reverse_cross_sibling_rejected.diagnostic.find(
                "pending entry") != std::string::npos,
        "graph ownership depended on cross-sibling append order");

  const auto reused_candidate =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, graph_call_host, 4U,
          *call_host_candidate, "graph_cpu_branch_reused_edge");
  check(reused_candidate.status ==
                pd::RootedDiscoveryGraphStatus::InvalidCandidate &&
            reused_candidate.nodes.empty(),
        "graph-wide discovery consumed one parent edge twice");
  auto stale_graph = graph_sll_alias;
  std::get<pd::RootedAliasGroupPlan>(
      stale_graph.nodes[1].plan)
      .entries[1]
      .word_offset ^= 1U;
  const auto stale_graph_rejected =
      pd::append_rooted_discovery_child_block(
          loaded, catalog, stale_graph, 4U,
          *call_host_candidate, "graph_cpu_branch_stale_graph");
  check(stale_graph_rejected.status ==
                pd::RootedDiscoveryGraphStatus::InvalidGraph &&
            stale_graph_rejected.root.request.words.empty() &&
            stale_graph_rejected.nodes.empty(),
        "graph replay accepted mutated earlier alias authority");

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
#ifdef PSP_FIRMWARE_THREADMAN
  firmware_threadman_discovery_frontier();
#endif
    malformed_images_reject_atomically();
    std::cout << "PRX entry catalog tests passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "PRX entry catalog test failed: " << exception.what()
              << '\n';
    return EXIT_FAILURE;
  }
}
