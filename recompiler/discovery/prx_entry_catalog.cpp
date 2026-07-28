#include "prx_entry_catalog.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <tuple>
#include <utility>

namespace psprecomp::recompiler::discovery {
namespace {

struct SegmentRange final {
  std::uint64_t begin{};
  std::uint64_t end{};
  std::size_t index{};
};

struct Candidate final {
  std::uint32_t pc{};
  PrxEntryOrigin origin;
};

PrxEntryCatalog reject(const PrxEntryCatalogStatus status,
                       std::string diagnostic) {
  PrxEntryCatalog result;
  result.status = status;
  result.diagnostic = std::move(diagnostic);
  return result;
}

bool origins_equal(const PrxEntryOrigin& left,
                   const PrxEntryOrigin& right) {
  return left.source == right.source &&
         left.module_name == right.module_name &&
         left.library_name == right.library_name && left.nid == right.nid &&
         left.library_version == right.library_version &&
         left.library_attributes == right.library_attributes;
}

auto origin_key(const Candidate& candidate) {
  return std::make_tuple(
      candidate.pc, static_cast<std::uint8_t>(candidate.origin.source),
      candidate.origin.library_name, candidate.origin.nid,
      candidate.origin.library_version, candidate.origin.library_attributes,
      candidate.origin.module_name);
}

}  // namespace

PrxEntryCatalog catalog_prx_entries(const baremetal::LoadedPrx& loaded,
                                    const PrxEntryCore core,
                                    const PrxEntryProfile profile) {
  if ((core != PrxEntryCore::Main &&
       core != PrxEntryCore::MediaEngine) ||
      (profile != PrxEntryProfile::Main &&
       profile != PrxEntryProfile::MediaEngine)) {
    return reject(PrxEntryCatalogStatus::InvalidRequest,
                  "PRX entry core or execution profile is invalid");
  }
  const bool main_core = core == PrxEntryCore::Main;
  const bool main_profile = profile == PrxEntryProfile::Main;
  if (main_core != main_profile) {
    return reject(PrxEntryCatalogStatus::InvalidRequest,
                  "PRX entry core and execution profile disagree");
  }

  std::vector<SegmentRange> ranges;
  ranges.reserve(loaded.segments.size());
  std::set<std::size_t> program_header_indices;
  for (std::size_t index = 0U; index < loaded.segments.size(); ++index) {
    const auto& segment = loaded.segments[index];
    if (loaded.memory == nullptr) {
      if (segment.attached_size != 0U) {
        return reject(
            PrxEntryCatalogStatus::InvalidImage,
            "loaded PT_LOAD has an attached extent without a memory owner");
      }
    } else if (segment.attached_size == 0U || !segment.bytes.empty()) {
      return reject(
          PrxEntryCatalogStatus::InvalidImage,
          "attached PT_LOAD storage disagrees with its memory owner");
    }
    const auto extent = segment.size();
    if (extent > std::numeric_limits<std::uint32_t>::max()) {
      return reject(PrxEntryCatalogStatus::InvalidImage,
                    "loaded PT_LOAD extent exceeds the catalog limit");
    }
    const auto end = static_cast<std::uint64_t>(segment.runtime_address) +
                     static_cast<std::uint64_t>(extent);
    if (end > (std::uint64_t{1} << 32U)) {
      return reject(PrxEntryCatalogStatus::InvalidImage,
                    "loaded PT_LOAD extent wraps the guest address space");
    }
    if (segment.file_size > extent) {
      return reject(PrxEntryCatalogStatus::InvalidImage,
                    "loaded PT_LOAD file extent exceeds its memory extent");
    }
    if (!segment.program_header_index.has_value()) {
      return reject(PrxEntryCatalogStatus::InvalidImage,
                    "loaded PT_LOAD lacks original program-header identity");
    }
    if (!program_header_indices
             .insert(*segment.program_header_index)
             .second) {
      return reject(
          PrxEntryCatalogStatus::InvalidImage,
          "loaded PT_LOADs have duplicate original program-header identity");
    }
    if (extent != 0U) {
      ranges.push_back(
          {segment.runtime_address, end, index});
    }
  }
  std::sort(ranges.begin(), ranges.end(),
            [](const SegmentRange& left, const SegmentRange& right) {
              return std::tie(left.begin, left.end, left.index) <
                     std::tie(right.begin, right.end, right.index);
            });
  for (std::size_t index = 1U; index < ranges.size(); ++index) {
    if (ranges[index].begin < ranges[index - 1U].end) {
      return reject(PrxEntryCatalogStatus::InvalidImage,
                    "loaded PT_LOAD extents overlap");
    }
  }

  const auto module_name =
      loaded.module_info.has_value() ? loaded.module_info->name : std::string{};
  std::vector<Candidate> candidates;
  if (loaded.entry != std::numeric_limits<std::uint32_t>::max()) {
    PrxEntryOrigin origin;
    origin.source = PrxEntrySource::ModuleEntry;
    origin.module_name = module_name;
    candidates.push_back({loaded.entry, std::move(origin)});
  }
  for (const auto& library : loaded.exports) {
    if (library.function_nids.size() !=
        library.function_addresses.size()) {
      return reject(PrxEntryCatalogStatus::InvalidImage,
                    "export function NID/address cardinality mismatch");
    }
    for (std::size_t index = 0U; index < library.function_nids.size();
         ++index) {
      PrxEntryOrigin origin;
      origin.source = PrxEntrySource::ExportFunction;
      origin.module_name = module_name;
      origin.library_name = library.name;
      origin.nid = library.function_nids[index];
      origin.library_version = library.version;
      origin.library_attributes = library.attributes;
      candidates.push_back(
          {library.function_addresses[index], std::move(origin)});
    }
  }
  std::sort(candidates.begin(), candidates.end(),
            [](const Candidate& left, const Candidate& right) {
              return origin_key(left) < origin_key(right);
            });

  std::vector<PrxEntry> entries;
  entries.reserve(candidates.size());
  for (const auto& candidate : candidates) {
    if ((candidate.pc & 3U) != 0U) {
      return reject(PrxEntryCatalogStatus::InvalidImage,
                    "PRX entry PC is not four-byte aligned");
    }
    const auto instruction_end =
        static_cast<std::uint64_t>(candidate.pc) + 4U;
    if (instruction_end > (std::uint64_t{1} << 32U)) {
      return reject(PrxEntryCatalogStatus::InvalidImage,
                    "PRX entry instruction wraps the guest address space");
    }

    const baremetal::LoadedSegment* containing = nullptr;
    for (const auto& segment : loaded.segments) {
      const auto memory_end =
          static_cast<std::uint64_t>(segment.runtime_address) +
          static_cast<std::uint64_t>(segment.size());
      const auto file_end =
          static_cast<std::uint64_t>(segment.runtime_address) +
          segment.file_size;
      const bool complete_memory =
          candidate.pc >= segment.runtime_address &&
          instruction_end <= memory_end;
      const bool complete_file =
          candidate.pc >= segment.runtime_address &&
          instruction_end <= file_end;
      const bool executable =
          (segment.flags & baremetal::kElfProgramFlagExecutable) != 0U;
      if (complete_memory && complete_file && executable) {
        if (containing != nullptr) {
          return reject(
              PrxEntryCatalogStatus::InvalidImage,
              "PRX entry belongs to multiple executable PT_LOAD extents");
        }
        containing = &segment;
      }
    }
    if (containing == nullptr) {
      return reject(
          PrxEntryCatalogStatus::InvalidImage,
          "PRX entry lacks one complete executable file-backed PT_LOAD");
    }

    if (entries.empty() || entries.back().pc != candidate.pc) {
      PrxEntry entry;
      entry.pc = candidate.pc;
      entry.core = core;
      entry.profile = profile;
      entry.segment.runtime_address = containing->runtime_address;
      entry.segment.memory_size =
          static_cast<std::uint32_t>(containing->size());
      entry.segment.file_size = containing->file_size;
      entry.segment.flags = containing->flags;
      entry.segment.program_header_index =
          containing->program_header_index;
      entries.push_back(std::move(entry));
    }
    auto& origins = entries.back().origins;
    if (origins.empty() ||
        !origins_equal(origins.back(), candidate.origin)) {
      origins.push_back(candidate.origin);
    }
  }

  PrxEntryCatalog result;
  result.status = PrxEntryCatalogStatus::Success;
  result.entries = std::move(entries);
  result.diagnostic = "PRX entry evidence cataloged";
  return result;
}

}  // namespace psprecomp::recompiler::discovery
