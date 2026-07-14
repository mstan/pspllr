#include "prx_loader.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>
#include <utility>

namespace psprecomp::baremetal {
namespace {

constexpr std::uint32_t kPtLoad = 1U;
constexpr std::uint32_t kShtNobits = 8U;
constexpr std::uint32_t kShfAlloc = 2U;
constexpr std::size_t kElfHeaderSize = 52U;
constexpr std::size_t kProgramHeaderSize = 32U;
constexpr std::size_t kSectionHeaderSize = 40U;
constexpr std::size_t kRelocationSize = 8U;

[[noreturn]] void fail(const std::string& message) { throw FormatError(message); }

void require(bool condition, const std::string& message) {
  if (!condition) {
    fail(message);
  }
}

std::uint16_t read_u16(const std::vector<std::uint8_t>& bytes,
                       std::size_t offset) {
  require(offset <= bytes.size() && bytes.size() - offset >= 2U,
          "truncated 16-bit field");
  return static_cast<std::uint16_t>(bytes[offset]) |
         static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[offset + 1U]) << 8U);
}

std::uint32_t read_u32(const std::vector<std::uint8_t>& bytes,
                       std::size_t offset) {
  require(offset <= bytes.size() && bytes.size() - offset >= 4U,
          "truncated 32-bit field");
  return static_cast<std::uint32_t>(bytes[offset]) |
         (static_cast<std::uint32_t>(bytes[offset + 1U]) << 8U) |
         (static_cast<std::uint32_t>(bytes[offset + 2U]) << 16U) |
         (static_cast<std::uint32_t>(bytes[offset + 3U]) << 24U);
}

void write_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
               std::uint32_t value) {
  require(offset <= bytes.size() && bytes.size() - offset >= 4U,
          "relocation write exceeds segment");
  bytes[offset] = static_cast<std::uint8_t>(value);
  bytes[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
  bytes[offset + 2U] = static_cast<std::uint8_t>(value >> 16U);
  bytes[offset + 3U] = static_cast<std::uint8_t>(value >> 24U);
}

void require_range(std::size_t offset, std::size_t size, std::size_t limit,
                   const std::string& description) {
  require(offset <= limit && size <= limit - offset,
          description + " exceeds file bounds");
}

bool is_power_of_two(std::uint32_t value) {
  return value != 0U && (value & (value - 1U)) == 0U;
}

void require_no_overlap(std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges,
                        const std::string& description) {
  std::sort(ranges.begin(), ranges.end());
  for (std::size_t i = 1; i < ranges.size(); ++i) {
    require(ranges[i - 1U].second <= ranges[i].first,
            "overlapping " + description);
  }
}

std::string section_name(const std::vector<std::uint8_t>& bytes,
                         const Section& string_table, std::uint32_t name_offset) {
  require(name_offset < string_table.size, "section name offset is out of range");
  const std::size_t begin = static_cast<std::size_t>(string_table.file_offset) + name_offset;
  const std::size_t end_limit = static_cast<std::size_t>(string_table.file_offset) +
                                string_table.size;
  const auto nul = std::find(bytes.begin() + static_cast<std::ptrdiff_t>(begin),
                             bytes.begin() + static_cast<std::ptrdiff_t>(end_limit), 0U);
  require(nul != bytes.begin() + static_cast<std::ptrdiff_t>(end_limit),
          "unterminated section name");
  return std::string(bytes.begin() + static_cast<std::ptrdiff_t>(begin), nul);
}

std::uint32_t checked_add32(std::uint32_t left, std::uint32_t right,
                            const std::string& description) {
  require(right <= std::numeric_limits<std::uint32_t>::max() - left,
          description + " overflows 32-bit address space");
  return left + right;
}

struct PendingHi {
  std::size_t segment{};
  std::uint32_t offset{};
  std::uint32_t original{};
};

LoadedSegment& target_segment(LoadedPrx& loaded, std::size_t index) {
  require(index < loaded.segments.size(), "relocation segment index is out of range");
  return loaded.segments[index];
}

std::size_t load_segment_index(const std::vector<ProgramSegment>& segments,
                               std::uint8_t program_header_index) {
  const auto found = std::find_if(
      segments.begin(), segments.end(),
      [program_header_index](const ProgramSegment& segment) {
        return segment.program_header_index == program_header_index;
      });
  require(found != segments.end(),
          "relocation program-header index does not reference PT_LOAD");
  return static_cast<std::size_t>(std::distance(segments.begin(), found));
}

const LoadedSegment& find_runtime_segment(const LoadedPrx& loaded,
                                          std::uint32_t address,
                                          std::size_t size) {
  for (const auto& segment : loaded.segments) {
    if (address >= segment.runtime_address) {
      const std::uint64_t offset =
          static_cast<std::uint64_t>(address) - segment.runtime_address;
      if (offset <= segment.bytes.size() && size <= segment.bytes.size() - offset) {
        return segment;
      }
    }
  }
  fail("import pointer does not reference loaded memory");
}

std::uint32_t read_runtime_u32(const LoadedPrx& loaded, std::uint32_t address) {
  const auto& segment = find_runtime_segment(loaded, address, 4U);
  const auto offset = static_cast<std::size_t>(address - segment.runtime_address);
  return read_u32(segment.bytes, offset);
}

std::string read_runtime_string(const LoadedPrx& loaded, std::uint32_t address) {
  const auto& segment = find_runtime_segment(loaded, address, 1U);
  const auto begin = static_cast<std::size_t>(address - segment.runtime_address);
  const auto max_end = std::min(segment.bytes.size(), begin + 256U);
  const auto nul = std::find(segment.bytes.begin() + static_cast<std::ptrdiff_t>(begin),
                             segment.bytes.begin() + static_cast<std::ptrdiff_t>(max_end), 0U);
  require(nul != segment.bytes.begin() + static_cast<std::ptrdiff_t>(max_end),
          "import library name is not terminated within 256 bytes");
  return std::string(segment.bytes.begin() + static_cast<std::ptrdiff_t>(begin), nul);
}

std::vector<ImportLibrary> inventory_imports(const std::vector<Section>& sections,
                                             LoadedPrx& loaded,
                                             std::uint32_t load_address) {
  std::vector<ImportLibrary> result;
  for (const auto& section : sections) {
    if (section.name != ".lib.stub") {
      continue;
    }
    std::uint32_t cursor = checked_add32(load_address, section.virtual_address,
                                         "import section address");
    const std::uint32_t end = checked_add32(cursor, section.size,
                                            "import section extent");
    while (cursor < end) {
      const auto& containing = find_runtime_segment(loaded, cursor, 20U);
      const auto local = static_cast<std::size_t>(cursor - containing.runtime_address);
      const std::uint8_t length_words = containing.bytes[local + 8U];
      require(length_words >= 5U, "import record is shorter than its fixed fields");
      const std::uint32_t record_size = static_cast<std::uint32_t>(length_words) * 4U;
      require(record_size <= end - cursor, "import record exceeds .lib.stub section");

      const std::uint32_t name_pointer = read_u32(containing.bytes, local);
      const std::uint8_t variable_count = containing.bytes[local + 9U];
      const std::uint16_t function_count = read_u16(containing.bytes, local + 10U);
      const std::uint32_t nid_pointer = read_u32(containing.bytes, local + 12U);
      const std::uint32_t function_stubs = read_u32(containing.bytes, local + 16U);
      const std::uint32_t variable_stubs =
          record_size >= 24U ? read_u32(containing.bytes, local + 20U) : 0U;

      ImportLibrary library;
      library.name = read_runtime_string(loaded, name_pointer);
      library.version = read_u16(containing.bytes, local + 4U);
      library.attributes = read_u16(containing.bytes, local + 6U);
      library.function_stubs = function_stubs;
      library.variable_stubs = variable_stubs;
      require(static_cast<std::uint64_t>(function_count) + variable_count <=
                  std::numeric_limits<std::uint32_t>::max() / 4U,
              "import NID count overflows");
      const std::uint32_t nid_count = function_count + variable_count;
      if (nid_count != 0U) {
        static_cast<void>(find_runtime_segment(loaded, nid_pointer,
                                               static_cast<std::size_t>(nid_count) * 4U));
      }
      for (std::uint32_t i = 0; i < nid_count; ++i) {
        const std::uint32_t nid = read_runtime_u32(loaded, nid_pointer + i * 4U);
        if (i < function_count) {
          library.function_nids.push_back(nid);
        } else {
          library.variable_nids.push_back(nid);
        }
      }
      if (function_count != 0U) {
        static_cast<void>(find_runtime_segment(loaded, function_stubs,
                                               static_cast<std::size_t>(function_count) * 8U));
      }
      if (variable_count != 0U) {
        require(variable_stubs != 0U, "variable imports lack a variable stub table");
        static_cast<void>(find_runtime_segment(loaded, variable_stubs,
                                               static_cast<std::size_t>(variable_count) * 8U));
      }
      result.push_back(std::move(library));
      cursor += record_size;
    }
    require(cursor == end, "import records do not exactly cover .lib.stub");
  }
  return result;
}

}  // namespace

FormatError::FormatError(const std::string& message) : std::runtime_error(message) {}

PrxImage PrxImage::from_file(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  require(stream.good(), "could not open PRX: " + path);
  std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>(stream), {});
  require(!stream.bad(), "failed while reading PRX: " + path);
  return parse(std::move(bytes));
}

PrxImage PrxImage::parse(std::vector<std::uint8_t> bytes) {
  require(bytes.size() >= kElfHeaderSize, "file is shorter than an ELF32 header");
  const std::array<std::uint8_t, 7> identity{{0x7fU, 'E', 'L', 'F', 1U, 1U, 1U}};
  require(std::equal(identity.begin(), identity.end(), bytes.begin()),
          "not an ELF32 little-endian version-1 file");
  require(read_u16(bytes, 16U) == kPspPrxType, "ELF is not a PSP PRX (e_type 0xffa0)");
  require(read_u16(bytes, 18U) == 8U, "ELF machine is not MIPS");
  require(read_u32(bytes, 20U) == 1U, "unsupported ELF version");
  require(read_u16(bytes, 40U) == kElfHeaderSize, "unexpected ELF32 header size");

  PrxImage image;
  image.file_bytes_ = std::move(bytes);
  image.type_ = read_u16(image.file_bytes_, 16U);
  image.entry_ = read_u32(image.file_bytes_, 24U);
  const std::uint32_t program_offset = read_u32(image.file_bytes_, 28U);
  const std::uint32_t section_offset = read_u32(image.file_bytes_, 32U);
  const std::uint16_t program_entry_size = read_u16(image.file_bytes_, 42U);
  const std::uint16_t program_count = read_u16(image.file_bytes_, 44U);
  const std::uint16_t section_entry_size = read_u16(image.file_bytes_, 46U);
  const std::uint16_t section_count = read_u16(image.file_bytes_, 48U);
  const std::uint16_t string_section_index = read_u16(image.file_bytes_, 50U);
  require(program_count != 0U, "PRX has no program headers");
  require(program_entry_size == kProgramHeaderSize, "unexpected ELF32 program header size");
  require(section_count != 0U && string_section_index != 0xffffU,
          "extended or absent section tables are unsupported");
  require(section_entry_size == kSectionHeaderSize, "unexpected ELF32 section header size");
  require_range(program_offset, static_cast<std::size_t>(program_count) * kProgramHeaderSize,
                image.file_bytes_.size(), "program header table");
  require_range(section_offset, static_cast<std::size_t>(section_count) * kSectionHeaderSize,
                image.file_bytes_.size(), "section header table");
  require(string_section_index < section_count, "section-name table index is out of range");

  std::vector<std::pair<std::uint64_t, std::uint64_t>> load_file_ranges;
  std::vector<std::pair<std::uint64_t, std::uint64_t>> load_virtual_ranges;
  for (std::size_t i = 0; i < program_count; ++i) {
    const std::size_t at = program_offset + i * kProgramHeaderSize;
    if (read_u32(image.file_bytes_, at) != kPtLoad) {
      continue;
    }
    ProgramSegment segment;
    segment.program_header_index = i;
    segment.file_offset = read_u32(image.file_bytes_, at + 4U);
    segment.virtual_address = read_u32(image.file_bytes_, at + 8U);
    segment.file_size = read_u32(image.file_bytes_, at + 16U);
    segment.memory_size = read_u32(image.file_bytes_, at + 20U);
    segment.flags = read_u32(image.file_bytes_, at + 24U);
    segment.alignment = read_u32(image.file_bytes_, at + 28U);
    require(segment.file_size <= segment.memory_size, "PT_LOAD filesz exceeds memsz");
    require_range(segment.file_offset, segment.file_size, image.file_bytes_.size(),
                  "PT_LOAD data");
    if (segment.alignment > 1U) {
      require(is_power_of_two(segment.alignment), "PT_LOAD alignment is not a power of two");
      require(segment.file_offset % segment.alignment ==
                  segment.virtual_address % segment.alignment,
              "PT_LOAD file and virtual addresses violate alignment congruence");
    }
    const std::uint64_t virtual_end =
        static_cast<std::uint64_t>(segment.virtual_address) + segment.memory_size;
    require(virtual_end <= (std::uint64_t{1} << 32U), "PT_LOAD virtual range overflows");
    if (segment.file_size != 0U) {
      load_file_ranges.emplace_back(segment.file_offset,
                                    static_cast<std::uint64_t>(segment.file_offset) +
                                        segment.file_size);
    }
    if (segment.memory_size != 0U) {
      load_virtual_ranges.emplace_back(segment.virtual_address, virtual_end);
    }
    image.segments_.push_back(segment);
  }
  require(!image.segments_.empty(), "PRX has no PT_LOAD segments");
  require_no_overlap(std::move(load_file_ranges), "PT_LOAD file ranges");
  require_no_overlap(std::move(load_virtual_ranges), "PT_LOAD virtual ranges");

  std::vector<std::uint32_t> name_offsets;
  std::vector<std::pair<std::uint64_t, std::uint64_t>> section_file_ranges;
  std::vector<std::pair<std::uint64_t, std::uint64_t>> alloc_virtual_ranges;
  for (std::size_t i = 0; i < section_count; ++i) {
    const std::size_t at = section_offset + i * kSectionHeaderSize;
    name_offsets.push_back(read_u32(image.file_bytes_, at));
    Section section;
    section.type = read_u32(image.file_bytes_, at + 4U);
    section.flags = read_u32(image.file_bytes_, at + 8U);
    section.virtual_address = read_u32(image.file_bytes_, at + 12U);
    section.file_offset = read_u32(image.file_bytes_, at + 16U);
    section.size = read_u32(image.file_bytes_, at + 20U);
    section.link = read_u32(image.file_bytes_, at + 24U);
    section.info = read_u32(image.file_bytes_, at + 28U);
    section.alignment = read_u32(image.file_bytes_, at + 32U);
    section.entry_size = read_u32(image.file_bytes_, at + 36U);
    if (section.alignment > 1U) {
      require(is_power_of_two(section.alignment), "section alignment is not a power of two");
    }
    if (section.type != kShtNobits && section.size != 0U) {
      require_range(section.file_offset, section.size, image.file_bytes_.size(),
                    "section data");
      section_file_ranges.emplace_back(section.file_offset,
                                       static_cast<std::uint64_t>(section.file_offset) +
                                           section.size);
    }
    if ((section.flags & kShfAlloc) != 0U && section.size != 0U) {
      const std::uint64_t end = static_cast<std::uint64_t>(section.virtual_address) +
                                section.size;
      require(end <= (std::uint64_t{1} << 32U), "allocated section range overflows");
      alloc_virtual_ranges.emplace_back(section.virtual_address, end);
    }
    image.sections_.push_back(std::move(section));
  }
  require_no_overlap(std::move(section_file_ranges), "section file ranges");
  require_no_overlap(std::move(alloc_virtual_ranges), "allocated section ranges");
  const Section& names = image.sections_[string_section_index];
  require(names.type == 3U, "section-name table is not SHT_STRTAB");
  for (std::size_t i = 0; i < image.sections_.size(); ++i) {
    image.sections_[i].name = section_name(image.file_bytes_, names, name_offsets[i]);
  }

  for (std::size_t section_index = 0; section_index < image.sections_.size();
       ++section_index) {
    const auto& section = image.sections_[section_index];
    if (section.type != kPspRelSectionType) {
      continue;
    }
    require(section.entry_size == kRelocationSize,
            "SHT_PSPREL entry size is not Elf32_Rel");
    require(section.size % kRelocationSize == 0U,
            "SHT_PSPREL size is not a whole number of entries");
    require(section.info < image.sections_.size(),
            "SHT_PSPREL target section index is out of range");
    for (std::size_t offset = 0; offset < section.size; offset += kRelocationSize) {
      const std::size_t at = section.file_offset + offset;
      Relocation relocation;
      relocation.section_index = section_index;
      relocation.offset = read_u32(image.file_bytes_, at);
      const std::uint32_t info = read_u32(image.file_bytes_, at + 4U);
      relocation.type = static_cast<MipsRelocation>(info & 0xffU);
      relocation.offset_segment = static_cast<std::uint8_t>((info >> 8U) & 0xffU);
      relocation.address_segment = static_cast<std::uint8_t>((info >> 16U) & 0xffU);
      require((info & 0xff000000U) == 0U, "SHT_PSPREL reserved r_info bits are nonzero");
      require(relocation.offset_segment < program_count,
              "SHT_PSPREL offset segment index is out of range");
      require(relocation.address_segment < program_count,
              "SHT_PSPREL address segment index is out of range");
      const std::size_t offset_load_segment =
          load_segment_index(image.segments_, relocation.offset_segment);
      static_cast<void>(load_segment_index(image.segments_, relocation.address_segment));
      require(relocation.offset <= image.segments_[offset_load_segment].memory_size &&
                  image.segments_[offset_load_segment].memory_size - relocation.offset >= 4U,
              "SHT_PSPREL destination exceeds segment");
      const std::uint64_t destination_address =
          static_cast<std::uint64_t>(image.segments_[offset_load_segment].virtual_address) +
          relocation.offset;
      const auto& target = image.sections_[section.info];
      require(destination_address >= target.virtual_address &&
                  destination_address + 4U <=
                      static_cast<std::uint64_t>(target.virtual_address) + target.size,
              "SHT_PSPREL destination lies outside its target section");
      image.relocations_.push_back(relocation);
    }
  }
  return image;
}

std::uint16_t PrxImage::type() const noexcept { return type_; }
std::uint32_t PrxImage::entry() const noexcept { return entry_; }
const std::vector<ProgramSegment>& PrxImage::segments() const noexcept { return segments_; }
const std::vector<Section>& PrxImage::sections() const noexcept { return sections_; }
const std::vector<Relocation>& PrxImage::relocations() const noexcept { return relocations_; }

LoadedPrx PrxImage::load(std::uint32_t load_address) const {
  LoadedPrx loaded;
  loaded.entry = checked_add32(load_address, entry_, "PRX entry");
  for (const auto& source : segments_) {
    LoadedSegment destination;
    destination.runtime_address = checked_add32(load_address, source.virtual_address,
                                                "PT_LOAD runtime address");
    const std::uint64_t runtime_end =
        static_cast<std::uint64_t>(destination.runtime_address) + source.memory_size;
    require(runtime_end <= (std::uint64_t{1} << 32U),
            "PT_LOAD runtime range overflows 32-bit address space");
    destination.bytes.resize(source.memory_size, 0U);
    std::copy_n(file_bytes_.begin() + static_cast<std::ptrdiff_t>(source.file_offset),
                source.file_size, destination.bytes.begin());
    loaded.segments.push_back(std::move(destination));
  }

  std::map<std::uint8_t, std::vector<PendingHi>> pending_hi;
  std::size_t relocation_section = std::numeric_limits<std::size_t>::max();
  for (const auto& relocation : relocations_) {
    if (relocation_section != relocation.section_index) {
      require(pending_hi.empty(), "R_MIPS_HI16 crosses a relocation-section boundary");
      relocation_section = relocation.section_index;
    }
    const std::size_t offset_load_segment =
        load_segment_index(segments_, relocation.offset_segment);
    const std::size_t address_load_segment =
        load_segment_index(segments_, relocation.address_segment);
    auto& destination = target_segment(loaded, offset_load_segment);
    const std::size_t offset = relocation.offset;
    const std::uint32_t original = read_u32(destination.bytes, offset);
    const std::uint32_t base = loaded.segments[address_load_segment].runtime_address;
    switch (relocation.type) {
      case MipsRelocation::none:
        break;
      case MipsRelocation::r16: {
        const std::int32_t addend = static_cast<std::int16_t>(original & 0xffffU);
        const std::uint32_t value = base + static_cast<std::uint32_t>(addend);
        write_u32(destination.bytes, offset, (original & 0xffff0000U) | (value & 0xffffU));
        break;
      }
      case MipsRelocation::r32:
        write_u32(destination.bytes, offset, original + base);
        break;
      case MipsRelocation::r26: {
        const std::uint32_t target = ((original & 0x03ffffffU) << 2U) + base;
        write_u32(destination.bytes, offset,
                  (original & 0xfc000000U) | ((target >> 2U) & 0x03ffffffU));
        break;
      }
      case MipsRelocation::hi16:
        pending_hi[relocation.address_segment].push_back(
            PendingHi{offset_load_segment, relocation.offset, original});
        break;
      case MipsRelocation::lo16: {
        const std::int32_t low = static_cast<std::int16_t>(original & 0xffffU);
        const std::uint32_t low_result = base + static_cast<std::uint32_t>(low);
        write_u32(destination.bytes, offset,
                  (original & 0xffff0000U) | (low_result & 0xffffU));
        auto found = pending_hi.find(relocation.address_segment);
        if (found == pending_hi.end()) {
          break;
        }
        for (const auto& pending : found->second) {
          auto& high_segment = target_segment(loaded, pending.segment);
          const std::uint32_t full =
              (pending.original & 0xffffU) * 0x10000U +
              static_cast<std::uint32_t>(low) + base;
          const std::uint32_t adjusted = full + 0x8000U;
          write_u32(high_segment.bytes, pending.offset,
                    (pending.original & 0xffff0000U) |
                        ((adjusted >> 16U) & 0xffffU));
        }
        pending_hi.erase(found);
        break;
      }
      case MipsRelocation::gprel16:
        // The PSP loadcore ignores this relocation type.
        break;
      case MipsRelocation::rel32:
        fail("R_MIPS_REL32 requires symbol semantics unavailable in SHT_PSPREL");
      default: {
        std::ostringstream message;
        message << "unsupported MIPS relocation type "
                << static_cast<unsigned int>(relocation.type);
        fail(message.str());
      }
    }
  }
  require(pending_hi.empty(), "unpaired R_MIPS_HI16 relocation");
  loaded.imports = inventory_imports(sections_, loaded, load_address);
  return loaded;
}

}  // namespace psprecomp::baremetal
