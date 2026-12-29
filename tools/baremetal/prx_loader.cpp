#include "prx_loader.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>
#include <string_view>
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

std::uint32_t low_mask(unsigned int bits) {
  require(bits <= 32U, "REL2 bit width exceeds 32 bits");
  return bits == 32U ? std::numeric_limits<std::uint32_t>::max()
                     : ((std::uint32_t{1} << bits) - 1U);
}

std::int64_t sign_extend(std::uint32_t value, unsigned int bits) {
  require(bits != 0U && bits <= 32U, "invalid REL2 signed field width");
  const std::uint32_t mask = low_mask(bits);
  value &= mask;
  const std::uint32_t sign = std::uint32_t{1} << (bits - 1U);
  return static_cast<std::int64_t>(value ^ sign) -
         static_cast<std::int64_t>(sign);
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

unsigned int rel2_segment_bits(std::size_t segment_count) {
  require(segment_count != 0U && segment_count <= 4U,
          "REL2 requires between 1 and 4 PT_LOAD segments");
  return segment_count < 3U ? 1U : 2U;
}

std::uint32_t add_rel2_delta(std::uint32_t base, std::int64_t delta) {
  const std::int64_t result = static_cast<std::int64_t>(base) + delta;
  require(result >= 0 &&
              static_cast<std::uint64_t>(result) <=
                  std::numeric_limits<std::uint32_t>::max(),
          "REL2 offset delta overflows 32-bit range");
  return static_cast<std::uint32_t>(result);
}

std::vector<CompressedRelocation> decode_rel2(
    const std::vector<std::uint8_t>& bytes, std::size_t file_offset,
    std::size_t file_size, const std::vector<ProgramSegment>& segments,
    RelocationDialect dialect) {
  require(dialect != RelocationDialect::unspecified,
          "PT_PRX_RELOC2 requires an explicit relocation dialect");
  require(dialect == RelocationDialect::loadcore ||
              dialect == RelocationDialect::reboot,
          "PT_PRX_RELOC2 dialect is invalid");
  require_range(file_offset, file_size, bytes.size(), "PT_PRX_RELOC2 data");
  require(file_size >= 6U, "PT_PRX_RELOC2 header is truncated");
  const std::size_t end = file_offset + file_size;
  require(read_u16(bytes, file_offset) == 0U,
          "PT_PRX_RELOC2 reserved header is nonzero");

  const unsigned int flag_bits = bytes[file_offset + 2U];
  const unsigned int type_bits = bytes[file_offset + 3U];
  const unsigned int segment_bits = rel2_segment_bits(segments.size());
  require(flag_bits != 0U && flag_bits <= 8U,
          "PT_PRX_RELOC2 flag bit width is invalid");
  require(type_bits != 0U && type_bits <= 8U,
          "PT_PRX_RELOC2 type bit width is invalid");
  require(flag_bits + type_bits + segment_bits < 16U,
          "PT_PRX_RELOC2 command fields leave no signed offset bits");

  const std::size_t flag_table = file_offset + 4U;
  const std::size_t flag_table_size = bytes[flag_table];
  require(flag_table_size > 1U && flag_table_size <= (std::size_t{1} << flag_bits),
          "PT_PRX_RELOC2 flag table size is invalid");
  require_range(flag_table, flag_table_size, end, "PT_PRX_RELOC2 flag table");
  const std::size_t type_table = flag_table + flag_table_size;
  require(type_table < end, "PT_PRX_RELOC2 type table is absent");
  const std::size_t type_table_size = bytes[type_table];
  require(type_table_size > 1U && type_table_size <= (std::size_t{1} << type_bits),
          "PT_PRX_RELOC2 type table size is invalid");
  require_range(type_table, type_table_size, end, "PT_PRX_RELOC2 type table");

  std::size_t cursor = type_table + type_table_size;
  std::size_t offset_segment = segments.size();
  std::uint32_t offset = 0U;
  std::int16_t addend = 0;
  std::uint8_t last_type = 0xffU;
  std::vector<CompressedRelocation> result;
  while (cursor < end) {
    require_range(cursor, 2U, end, "PT_PRX_RELOC2 command");
    const std::uint32_t command = read_u16(bytes, cursor);
    cursor += 2U;
    const std::uint32_t flag_index = command & low_mask(flag_bits);
    require(flag_index != 0U && flag_index < flag_table_size,
            "PT_PRX_RELOC2 flag table index is invalid");
    const std::uint8_t flag = bytes[flag_table + flag_index];
    require((flag & 0xc0U) == 0U, "PT_PRX_RELOC2 flag uses reserved bits");
    const std::size_t segment =
        (command >> flag_bits) & low_mask(segment_bits);
    require(segment < segments.size(),
            "PT_PRX_RELOC2 segment index is out of range");
    const std::uint8_t offset_mode = flag & 0x06U;

    if ((flag & 0x01U) == 0U) {
      require((flag & 0x38U) == 0U,
              "PT_PRX_RELOC2 base command carries addend flags");
      offset_segment = segment;
      if (offset_mode == 0U) {
        offset = command >> (flag_bits + segment_bits);
      } else if (offset_mode == 4U) {
        require_range(cursor, 4U, end, "PT_PRX_RELOC2 absolute base");
        offset = read_u32(bytes, cursor);
        cursor += 4U;
      } else {
        fail("PT_PRX_RELOC2 base command has invalid offset mode");
      }
      continue;
    }

    require(offset_segment < segments.size(),
            "PT_PRX_RELOC2 relocation precedes its base command");
    const std::uint32_t type_index =
        (command >> (flag_bits + segment_bits)) & low_mask(type_bits);
    require(type_index != 0U && type_index < type_table_size,
            "PT_PRX_RELOC2 type table index is invalid");
    std::uint8_t type = bytes[type_table + type_index];
    if (dialect == RelocationDialect::reboot) {
      constexpr std::array<std::uint8_t, 8U> kRebootTypeRemapping{
          0U, 3U, 6U, 7U, 1U, 2U, 4U, 5U};
      require(type < kRebootTypeRemapping.size(),
              "reboot PT_PRX_RELOC2 type is unsupported");
      type = kRebootTypeRemapping[type];
    }
    require(type <= 7U, "PT_PRX_RELOC2 relocation type is unsupported");

    const unsigned int short_delta_bits =
        16U - flag_bits - segment_bits - type_bits;
    const std::uint32_t short_delta =
        command >> (flag_bits + segment_bits + type_bits);
    if (offset_mode == 0U) {
      offset = add_rel2_delta(offset, sign_extend(short_delta, short_delta_bits));
    } else if (offset_mode == 2U) {
      require_range(cursor, 2U, end, "PT_PRX_RELOC2 long offset delta");
      const unsigned int long_delta_bits = short_delta_bits + 16U;
      const std::uint32_t long_delta =
          (short_delta << 16U) | read_u16(bytes, cursor);
      cursor += 2U;
      offset = add_rel2_delta(offset, sign_extend(long_delta, long_delta_bits));
    } else if (offset_mode == 4U) {
      require_range(cursor, 4U, end, "PT_PRX_RELOC2 absolute offset");
      offset = read_u32(bytes, cursor);
      cursor += 4U;
    } else {
      fail("PT_PRX_RELOC2 relocation has invalid offset mode");
    }

    const std::uint8_t addend_mode = flag & 0x38U;
    if (addend_mode == 0U) {
      addend = 0;
    } else if (addend_mode == 8U) {
      if (last_type != 4U) {
        addend = 0;
      }
    } else if (addend_mode == 0x10U) {
      require_range(cursor, 2U, end, "PT_PRX_RELOC2 explicit addend");
      addend = static_cast<std::int16_t>(
          sign_extend(read_u16(bytes, cursor), 16U));
      cursor += 2U;
    } else {
      fail("PT_PRX_RELOC2 relocation has invalid addend mode");
    }

    const auto& target = segments[offset_segment];
    require(offset <= target.file_size && target.file_size - offset >= 4U,
            "PT_PRX_RELOC2 destination exceeds PT_LOAD file data");
    result.push_back(CompressedRelocation{
        offset, static_cast<std::uint8_t>(offset_segment),
        static_cast<std::uint8_t>(segment), type, addend});
    last_type = type;
  }
  return result;
}

const LoadedSegment& find_runtime_segment(const LoadedPrx& loaded,
                                          std::uint32_t address,
                                          std::size_t size,
                                          std::string_view description) {
  for (const auto& segment : loaded.segments) {
    if (address >= segment.runtime_address) {
      const std::uint64_t offset =
          static_cast<std::uint64_t>(address) - segment.runtime_address;
      if (offset <= segment.bytes.size() && size <= segment.bytes.size() - offset) {
        return segment;
      }
    }
  }
  fail(std::string(description) + " does not reference one loaded segment");
}

void require_runtime_boundary(const LoadedPrx& loaded, std::uint32_t address,
                              const std::string& description) {
  for (const auto& segment : loaded.segments) {
    const std::uint64_t end =
        static_cast<std::uint64_t>(segment.runtime_address) +
        segment.bytes.size();
    if (address >= segment.runtime_address &&
        static_cast<std::uint64_t>(address) <= end) {
      return;
    }
  }
  fail(description + " is not a loaded address or one-past boundary");
}

std::uint32_t read_runtime_u32(const LoadedPrx& loaded, std::uint32_t address,
                               const std::string& description) {
  const auto& segment = find_runtime_segment(loaded, address, 4U, description);
  const auto offset = static_cast<std::size_t>(address - segment.runtime_address);
  return read_u32(segment.bytes, offset);
}

std::string read_runtime_string(const LoadedPrx& loaded, std::uint32_t address,
                                const std::string& description) {
  const auto& segment = find_runtime_segment(loaded, address, 1U, description);
  const auto begin = static_cast<std::size_t>(address - segment.runtime_address);
  const auto max_end = std::min(segment.bytes.size(), begin + 256U);
  const auto nul = std::find(segment.bytes.begin() + static_cast<std::ptrdiff_t>(begin),
                             segment.bytes.begin() + static_cast<std::ptrdiff_t>(max_end), 0U);
  require(nul != segment.bytes.begin() + static_cast<std::ptrdiff_t>(max_end),
          description + " is not terminated within 256 bytes");
  return std::string(segment.bytes.begin() + static_cast<std::ptrdiff_t>(begin), nul);
}

std::size_t checked_table_size(std::uint32_t count, std::size_t stride,
                               const std::string& description) {
  require(count <= std::numeric_limits<std::size_t>::max() / stride,
          description + " size overflows");
  return static_cast<std::size_t>(count) * stride;
}

std::vector<ImportLibrary> inventory_import_range(
    const LoadedPrx& loaded, std::uint32_t begin, std::uint32_t end,
    const std::string& description) {
  require(begin <= end, description + " range is reversed");
  require_runtime_boundary(loaded, begin, description + " start");
  require_runtime_boundary(loaded, end, description + " end");
  std::vector<ImportLibrary> result;
  std::uint32_t cursor = begin;
  while (cursor < end) {
    const auto& prefix = find_runtime_segment(
        loaded, cursor, 12U, description + " record header");
    const auto prefix_offset =
        static_cast<std::size_t>(cursor - prefix.runtime_address);
    const std::uint8_t length_words = prefix.bytes[prefix_offset + 8U];
    require(length_words >= 5U,
            "import record length is unsupported");
    const std::uint32_t record_size =
        static_cast<std::uint32_t>(length_words) * 4U;
    require(record_size <= end - cursor,
            "import record exceeds " + description);
    const auto& containing = find_runtime_segment(
        loaded, cursor, record_size, description + " record");
    const auto local =
        static_cast<std::size_t>(cursor - containing.runtime_address);

    const std::uint32_t name_pointer = read_u32(containing.bytes, local);
    const std::uint8_t raw_variable_count = containing.bytes[local + 9U];
    const std::uint32_t alternate_variable_count_word =
        length_words >= 7U ? read_u32(containing.bytes, local + 24U) : 0U;
    const auto alternate_variable_count = static_cast<std::uint16_t>(
        alternate_variable_count_word & 0xffffU);
    const std::uint16_t variable_count =
        length_words < 6U
            ? 0U
            : std::max<std::uint16_t>(raw_variable_count,
                                      alternate_variable_count);
    const std::uint16_t function_count =
        read_u16(containing.bytes, local + 10U);
    const std::uint32_t nid_pointer =
        read_u32(containing.bytes, local + 12U);
    const std::uint32_t function_stubs =
        read_u32(containing.bytes, local + 16U);
    const std::uint32_t variable_stubs =
        length_words >= 6U ? read_u32(containing.bytes, local + 20U) : 0U;

    ImportLibrary library;
    library.runtime_address = cursor;
    library.entry_length_words = length_words;
    library.variable_stub_count = raw_variable_count;
    library.alternate_variable_count_word = alternate_variable_count_word;
    require(name_pointer != 0U, "import library has a null name pointer");
    library.name_address = name_pointer;
    library.name = read_runtime_string(
        loaded, name_pointer, "import library name");
    library.version = read_u16(containing.bytes, local + 4U);
    library.attributes = read_u16(containing.bytes, local + 6U);
    library.nid_table_address = nid_pointer;
    library.function_stubs = function_stubs;
    library.variable_stubs = variable_stubs;
    if (function_count != 0U) {
      const auto nid_bytes =
          checked_table_size(function_count, 4U, "import function NID table");
      static_cast<void>(find_runtime_segment(
          loaded, nid_pointer, nid_bytes, "import function NID table"));
      static_cast<void>(find_runtime_segment(
          loaded, function_stubs,
          checked_table_size(function_count, 8U, "import function stub table"),
          "import function stub table"));
      for (std::uint32_t i = 0; i < function_count; ++i) {
        const auto address = checked_add32(
            nid_pointer, i * 4U, "import function NID address");
        library.function_nids.push_back(read_runtime_u32(
            loaded, address, "import function NID"));
      }
    }
    if (variable_count != 0U) {
      require(variable_stubs != 0U,
              "variable imports lack a variable stub table");
      static_cast<void>(find_runtime_segment(
          loaded, variable_stubs,
          checked_table_size(variable_count, 8U, "import variable stub table"),
          "import variable stub table"));
      for (std::uint32_t i = 0; i < variable_count; ++i) {
        const auto entry = checked_add32(
            variable_stubs, i * 8U, "import variable stub address");
        const auto target = read_runtime_u32(
            loaded, entry, "import variable stub target");
        library.variable_relocation_addresses.push_back(target);
        library.variable_nids.push_back(read_runtime_u32(
            loaded, checked_add32(entry, 4U, "import variable NID address"),
            "import variable NID"));
      }
    }
    result.push_back(std::move(library));
    cursor += record_size;
  }
  require(cursor == end, "import records do not exactly cover " + description);
  return result;
}

std::vector<ImportLibrary> inventory_section_imports(
    const std::vector<Section>& sections, const LoadedPrx& loaded,
    std::uint32_t load_address) {
  std::vector<ImportLibrary> result;
  for (const auto& section : sections) {
    if (section.name != ".lib.stub") {
      continue;
    }
    const auto begin = checked_add32(load_address, section.virtual_address,
                                     "import section address");
    const auto end = checked_add32(begin, section.size,
                                   "import section extent");
    auto libraries = inventory_import_range(loaded, begin, end,
                                             ".lib.stub section");
    result.insert(result.end(), std::make_move_iterator(libraries.begin()),
                  std::make_move_iterator(libraries.end()));
  }
  return result;
}

std::vector<ExportLibrary> inventory_export_range(
    const LoadedPrx& loaded, std::uint32_t begin, std::uint32_t end) {
  require(begin <= end, "module export range is reversed");
  require_runtime_boundary(loaded, begin, "module export range start");
  require_runtime_boundary(loaded, end, "module export range end");
  std::vector<ExportLibrary> result;
  std::uint32_t cursor = begin;
  while (cursor < end) {
    const auto& prefix = find_runtime_segment(
        loaded, cursor, 12U, "export record header");
    const auto prefix_offset =
        static_cast<std::size_t>(cursor - prefix.runtime_address);
    const std::uint8_t length_words = prefix.bytes[prefix_offset + 8U];
    require(length_words == 4U || length_words == 5U,
            "export record length is unsupported");
    const std::uint32_t record_size =
        static_cast<std::uint32_t>(length_words) * 4U;
    require(record_size <= end - cursor,
            "export record exceeds module export range");
    const auto& containing = find_runtime_segment(
        loaded, cursor, record_size, "export record");
    const auto local =
        static_cast<std::size_t>(cursor - containing.runtime_address);
    const std::uint32_t name_pointer = read_u32(containing.bytes, local);
    std::uint16_t variable_count = containing.bytes[local + 9U];
    const std::uint16_t function_count =
        read_u16(containing.bytes, local + 10U);
    const std::uint32_t entry_pointer =
        read_u32(containing.bytes, local + 12U);
    if (length_words == 5U) {
      variable_count = std::max(
          variable_count, read_u16(containing.bytes, local + 16U));
    }
    const std::uint32_t entry_count =
        static_cast<std::uint32_t>(function_count) + variable_count;

    ExportLibrary library;
    if (name_pointer != 0U) {
      library.name = read_runtime_string(
          loaded, name_pointer, "export library name");
    }
    library.version = read_u16(containing.bytes, local + 4U);
    library.attributes = read_u16(containing.bytes, local + 6U);
    if (entry_count != 0U) {
      static_cast<void>(find_runtime_segment(
          loaded, entry_pointer,
          checked_table_size(entry_count, 8U, "export entry table"),
          "export entry table"));
    }
    for (std::uint32_t i = 0; i < entry_count; ++i) {
      const auto nid_address = checked_add32(
          entry_pointer, i * 4U, "export NID address");
      const auto target_address = checked_add32(
          entry_pointer, (entry_count + i) * 4U,
          "export target-table address");
      const auto nid = read_runtime_u32(loaded, nid_address, "export NID");
      const auto target =
          read_runtime_u32(loaded, target_address, "export target");
      if (i < function_count) {
        library.function_nids.push_back(nid);
        library.function_addresses.push_back(target);
      } else {
        library.variable_nids.push_back(nid);
        library.variable_addresses.push_back(target);
      }
    }
    result.push_back(std::move(library));
    cursor += record_size;
  }
  require(cursor == end,
          "export records do not exactly cover module export range");
  require(std::count_if(result.begin(), result.end(),
                        [](const ExportLibrary& library) {
                          return !library.name.has_value();
                        }) == 1,
          "module export range must contain exactly one anonymous table");
  return result;
}

ModuleInfo read_module_info(const LoadedPrx& loaded,
                            std::uint32_t runtime_address) {
  const auto& segment = find_runtime_segment(
      loaded, runtime_address, 52U, "SceModuleInfo");
  const auto local =
      static_cast<std::size_t>(runtime_address - segment.runtime_address);
  const auto name_begin = segment.bytes.begin() +
                          static_cast<std::ptrdiff_t>(local + 4U);
  const auto name_end = name_begin + 28;
  const auto nul = std::find(name_begin, name_end, 0U);
  require(nul != name_end, "SceModuleInfo name is not terminated");

  ModuleInfo info;
  info.runtime_address = runtime_address;
  info.attributes = read_u16(segment.bytes, local);
  info.version = read_u16(segment.bytes, local + 2U);
  info.name = std::string(name_begin, nul);
  info.global_pointer = read_u32(segment.bytes, local + 32U);
  info.export_top = read_u32(segment.bytes, local + 36U);
  info.export_end = read_u32(segment.bytes, local + 40U);
  info.import_top = read_u32(segment.bytes, local + 44U);
  info.import_end = read_u32(segment.bytes, local + 48U);
  return info;
}

}  // namespace

FormatError::FormatError(const std::string& message) : std::runtime_error(message) {}

PrxImage PrxImage::from_file(const std::string& path,
                             RelocationDialect dialect) {
  std::ifstream stream(path, std::ios::binary);
  require(stream.good(), "could not open PRX: " + path);
  std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>(stream), {});
  require(!stream.bad(), "failed while reading PRX: " + path);
  return parse(std::move(bytes), dialect);
}

PrxImage PrxImage::parse(std::vector<std::uint8_t> bytes,
                         RelocationDialect dialect) {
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
  require_range(program_offset, static_cast<std::size_t>(program_count) * kProgramHeaderSize,
                image.file_bytes_.size(), "program header table");
  const bool has_sections = section_count != 0U;
  if (has_sections) {
    require(string_section_index != 0xffffU,
            "extended section-name table indices are unsupported");
    require(section_entry_size == kSectionHeaderSize,
            "unexpected ELF32 section header size");
    require_range(section_offset,
                  static_cast<std::size_t>(section_count) * kSectionHeaderSize,
                  image.file_bytes_.size(), "section header table");
    require(string_section_index < section_count,
            "section-name table index is out of range");
  } else {
    require(section_offset == 0U && section_entry_size == 0U &&
                string_section_index == 0U,
            "absent section table has noncanonical ELF header fields");
  }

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
    segment.physical_address = read_u32(image.file_bytes_, at + 12U);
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

  std::size_t rel2_segments = 0U;
  for (std::size_t i = 0; i < program_count; ++i) {
    const std::size_t at = program_offset + i * kProgramHeaderSize;
    if (read_u32(image.file_bytes_, at) != kPspRel2SegmentType) {
      continue;
    }
    ++rel2_segments;
    require(rel2_segments == 1U,
            "multiple PT_PRX_RELOC2 segments are unsupported");
    require(!has_sections,
            "PT_PRX_RELOC2 cannot be combined with a section table");
    require(i == image.segments_.size(),
            "PT_PRX_RELOC2 must immediately follow contiguous PT_LOAD headers");
    for (std::size_t segment_index = 0; segment_index < image.segments_.size();
         ++segment_index) {
      require(image.segments_[segment_index].program_header_index == segment_index,
              "PT_PRX_RELOC2 cannot follow a non-PT_LOAD program header");
    }
    const std::uint32_t file_offset = read_u32(image.file_bytes_, at + 4U);
    const std::uint32_t file_size = read_u32(image.file_bytes_, at + 16U);
    image.compressed_relocations_ =
        decode_rel2(image.file_bytes_, file_offset, file_size, image.segments_, dialect);
  }
  if (!has_sections && rel2_segments == 1U) {
    const auto& first = image.segments_.front();
    if (first.physical_address != first.virtual_address) {
      const std::uint32_t raw_offset =
          first.physical_address & 0x1fffffffU;
      require(raw_offset >= first.file_offset &&
                  raw_offset - first.file_offset <= first.file_size &&
                  first.file_size - (raw_offset - first.file_offset) >= 52U,
              "SceModuleInfo does not lie in the first PT_LOAD file payload");
      image.module_info_file_offset_ = raw_offset;
    }
  }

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
  if (has_sections) {
    const Section& names = image.sections_[string_section_index];
    require(names.type == 3U, "section-name table is not SHT_STRTAB");
    for (std::size_t i = 0; i < image.sections_.size(); ++i) {
      image.sections_[i].name = section_name(image.file_bytes_, names, name_offsets[i]);
    }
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
    // Firmware 6.61 loadcore.prx (SHA-256 a5604fdb...a809f, text offsets) tests
    // only SHF_ALLOC of the sh_info section: `andi t9,flags,2` at 0x4D00 and the
    // skip at 0x4D04. It then relocates sh_size / sh_entsize records through
    // 0x5280 without reading the target's extent. The records are bound by their
    // r_info segments: retail linkers emit sh_info values that name a
    // neighbouring allocated section. Same rule in uOFW loadelf.c:697 and PPSSPP
    // Core/ELF/ElfReader.cpp:779-788 (31e94fcf).
    if ((image.sections_[section.info].flags & kShfAlloc) == 0U) {
      continue;
    }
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
const std::vector<CompressedRelocation>& PrxImage::compressed_relocations() const noexcept {
  return compressed_relocations_;
}

LoadedPrx PrxImage::load(std::uint32_t load_address) const {
  LoadedPrx loaded;
  loaded.entry = entry_ == std::numeric_limits<std::uint32_t>::max()
                     ? entry_
                     : checked_add32(load_address, entry_, "PRX entry");
  for (const auto& source : segments_) {
    if (source.alignment > 1U) {
      require(load_address % source.alignment == 0U,
              "PRX load address violates PT_LOAD alignment");
    }
    LoadedSegment destination;
    destination.runtime_address = checked_add32(load_address, source.virtual_address,
                                                "PT_LOAD runtime address");
    const std::uint64_t runtime_end =
        static_cast<std::uint64_t>(destination.runtime_address) + source.memory_size;
    require(runtime_end <= (std::uint64_t{1} << 32U),
            "PT_LOAD runtime range overflows 32-bit address space");
    destination.bytes.resize(source.memory_size, 0U);
    destination.file_size = source.file_size;
    destination.flags = source.flags;
    destination.program_header_index = source.program_header_index;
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

  for (const auto& relocation : compressed_relocations_) {
    auto& destination = target_segment(loaded, relocation.offset_segment);
    const std::size_t offset = relocation.offset;
    const std::uint32_t original = read_u32(destination.bytes, offset);
    const std::uint32_t base =
        target_segment(loaded, relocation.address_segment).runtime_address;
    switch (relocation.type) {
      case 0U:
        break;
      case 1U:
      case 5U: {
        const std::uint32_t value = (original & 0xffffU) + base;
        write_u32(destination.bytes, offset,
                  (original & 0xffff0000U) | (value & 0xffffU));
        break;
      }
      case 2U:
        write_u32(destination.bytes, offset, original + base);
        break;
      case 3U:
      case 6U:
      case 7U: {
        require((base & 3U) == 0U,
                "PT_PRX_RELOC2 jump relocation base is not word-aligned");
        const std::uint32_t target =
            ((original & 0x03ffffffU) << 2U) + base;
        std::uint32_t opcode = original & 0xfc000000U;
        if (relocation.type == 6U) {
          opcode = 0x08000000U;
        } else if (relocation.type == 7U) {
          opcode = 0x0c000000U;
        }
        write_u32(destination.bytes, offset,
                  opcode | ((target >> 2U) & 0x03ffffffU));
        break;
      }
      case 4U: {
        std::uint32_t value = (original & 0xffffU) << 16U;
        value += static_cast<std::uint32_t>(
            static_cast<std::int32_t>(relocation.addend));
        value += base;
        if ((value & 0x8000U) != 0U) {
          value += 0x10000U;
        }
        write_u32(destination.bytes, offset,
                  (original & 0xffff0000U) | ((value >> 16U) & 0xffffU));
        break;
      }
      default:
        fail("PT_PRX_RELOC2 relocation type escaped parse validation");
    }
  }
  loaded.imports = inventory_section_imports(sections_, loaded, load_address);
  std::optional<std::uint32_t> module_runtime_address;
  if (module_info_file_offset_.has_value()) {
    const auto& source = segments_.front();
    const auto segment_runtime = checked_add32(
        load_address, source.virtual_address,
        "SceModuleInfo segment runtime address");
    const auto module_runtime = checked_add32(
        segment_runtime, *module_info_file_offset_ - source.file_offset,
        "SceModuleInfo runtime address");
    module_runtime_address = module_runtime;
  } else {
    // Ordinary section-backed game PRXs carry SceModuleInfo here. Retain its
    // original export inventory as well as the .lib.stub import inventory:
    // offline source generation must link the disc's original libraries.
    for (const auto& section : sections_) {
      if (section.name == ".rodata.sceModuleInfo") {
        require(section.size >= 52U && (section.flags & 2U) != 0U,
                "invalid allocated SceModuleInfo section");
        module_runtime_address = checked_add32(
            load_address, section.virtual_address,
            "section-backed SceModuleInfo runtime address");
        break;
      }
    }
  }
  if (module_runtime_address.has_value()) {
    loaded.module_info = read_module_info(loaded, *module_runtime_address);
    loaded.exports = inventory_export_range(
        loaded, loaded.module_info->export_top,
        loaded.module_info->export_end);
    loaded.imports = inventory_import_range(
        loaded, loaded.module_info->import_top,
        loaded.module_info->import_end, "module import range");
  }
  return loaded;
}

}  // namespace psprecomp::baremetal
