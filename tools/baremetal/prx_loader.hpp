#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace psprecomp::baremetal {

constexpr std::uint16_t kPspPrxType = 0xffa0U;
constexpr std::uint32_t kPspRelSectionType = 0x700000a0U;
constexpr std::uint32_t kPspRel2SegmentType = 0x700000a1U;
constexpr std::uint32_t kElfProgramFlagExecutable = 0x1U;
constexpr std::uint32_t kElfProgramFlagWritable = 0x2U;
constexpr std::uint32_t kElfProgramFlagReadable = 0x4U;

enum class RelocationDialect : std::uint8_t {
  // Section-backed inputs need no REL2 dialect. Encountering PT_PRX_RELOC2
  // with this selection fails closed so firmware callers must choose.
  unspecified,
  // The REL2 type numbering consumed by loadcore and ordinary firmware PRXs.
  loadcore,
  // Early-boot loadcore/sysmem images use a different type numbering.  It is
  // an explicit option so callers cannot accidentally apply ordinary
  // loadcore rules.
  reboot,
};

enum class MipsRelocation : std::uint8_t {
  none = 0,
  r16 = 1,
  r32 = 2,
  rel32 = 3,
  r26 = 4,
  hi16 = 5,
  lo16 = 6,
  gprel16 = 7,
};

class FormatError final : public std::runtime_error {
 public:
  explicit FormatError(const std::string& message);
};

struct ProgramSegment {
  std::size_t program_header_index{};
  std::uint32_t file_offset{};
  std::uint32_t virtual_address{};
  std::uint32_t physical_address{};
  std::uint32_t file_size{};
  std::uint32_t memory_size{};
  std::uint32_t flags{};
  std::uint32_t alignment{};
};

struct Section {
  std::string name;
  std::uint32_t type{};
  std::uint32_t flags{};
  std::uint32_t virtual_address{};
  std::uint32_t file_offset{};
  std::uint32_t size{};
  std::uint32_t link{};
  std::uint32_t info{};
  std::uint32_t alignment{};
  std::uint32_t entry_size{};
};

struct Relocation {
  std::size_t section_index{};
  std::uint32_t offset{};
  MipsRelocation type{};
  // PSP relocation indices address the original ELF program-header table,
  // including any non-PT_LOAD entries. They are not compact PT_LOAD indices.
  std::uint8_t offset_segment{};
  std::uint8_t address_segment{};
};

struct CompressedRelocation {
  std::uint32_t offset{};
  // REL2 uses compact loaded-segment indices. The current parser also requires
  // all PT_LOAD headers to precede PT_PRX_RELOC2 contiguously.
  std::uint8_t offset_segment{};
  std::uint8_t address_segment{};
  std::uint8_t type{};
  std::int16_t addend{};
};

struct ImportLibrary {
  std::string name;
  std::uint16_t version{};
  std::uint16_t attributes{};
  std::uint8_t entry_length_words{};
  std::uint8_t variable_stub_count{};
  std::uint32_t alternate_variable_count_word{};
  std::vector<std::uint32_t> function_nids;
  std::vector<std::uint32_t> variable_nids;
  std::vector<std::uint32_t> variable_relocation_addresses;
  std::uint32_t name_address{};
  std::uint32_t nid_table_address{};
  std::uint32_t function_stubs{};
  std::uint32_t variable_stubs{};
  // Exact guest address of the SceStubLibraryEntryTable record. LoadCore uses
  // this identity to deduplicate durable linked/unlinked clients.
  std::uint32_t runtime_address{};

  // CopyLibStub keeps the raw byte count for cache decisions, while the
  // variable linker uses max(raw, low16(alternate word)) for records of seven
  // or more words. Manually assembled specifications with no record length
  // retain vector-based legacy behavior.
  [[nodiscard]] bool has_raw_variable_stubs() const noexcept {
    return entry_length_words == 0U ? !variable_nids.empty()
                                    : variable_stub_count != 0U;
  }
};

struct ExportLibrary {
  // Anonymous tables (notably the module's syslib table) carry a null name.
  std::optional<std::string> name;
  std::uint16_t version{};
  std::uint16_t attributes{};
  std::vector<std::uint32_t> function_nids;
  std::vector<std::uint32_t> variable_nids;
  std::vector<std::uint32_t> function_addresses;
  std::vector<std::uint32_t> variable_addresses;
};

struct ModuleInfo {
  std::uint32_t runtime_address{};
  std::uint16_t attributes{};
  std::uint16_t version{};
  std::string name;
  std::uint32_t global_pointer{};
  std::uint32_t export_top{};
  std::uint32_t export_end{};
  std::uint32_t import_top{};
  std::uint32_t import_end{};
};

struct LoadedSegment {
  LoadedSegment() = default;
  LoadedSegment(std::uint32_t runtime_address_value,
                std::vector<std::uint8_t> bytes_value)
      : runtime_address(runtime_address_value), bytes(std::move(bytes_value)) {}
  LoadedSegment(std::uint32_t runtime_address_value,
                std::vector<std::uint8_t> bytes_value,
                std::uint32_t attached_size_value,
                std::uint32_t file_size_value, std::uint32_t flags_value,
                std::optional<std::size_t> program_header_index_value)
      : runtime_address(runtime_address_value),
        bytes(std::move(bytes_value)),
        attached_size(attached_size_value),
        file_size(file_size_value),
        flags(flags_value),
        program_header_index(program_header_index_value) {}

  std::uint32_t runtime_address{};
  std::vector<std::uint8_t> bytes;
  // Set when ownership moves to attached guest memory and bytes is released.
  // Unattached/offline images use bytes.size().
  std::uint32_t attached_size{};
  // PT_LOAD evidence retained for post-load discovery. file_size excludes the
  // zero-filled BSS tail represented by size(). Hand-assembled LoadedPrx
  // values must set these explicitly before requesting executable discovery.
  std::uint32_t file_size{};
  std::uint32_t flags{};
  std::optional<std::size_t> program_header_index;

  [[nodiscard]] std::size_t size() const noexcept {
    return attached_size != 0U ? attached_size : bytes.size();
  }
};

// Optional authoritative memory for a loaded image. Offline tooling leaves
// this null and uses segment byte vectors; runtime integration moves those
// bytes into one guest memory and routes every later linker read/write here.
class LoadedPrxMemory {
 public:
  virtual ~LoadedPrxMemory() = default;
  [[nodiscard]] virtual std::uint32_t read_u32(std::uint32_t address) = 0;
  virtual void write_u32(std::uint32_t address, std::uint32_t value) = 0;
};

struct LoadedPrx {
  std::uint32_t entry{};
  std::vector<LoadedSegment> segments;
  std::optional<ModuleInfo> module_info;
  std::vector<ExportLibrary> exports;
  std::vector<ImportLibrary> imports;
  std::shared_ptr<LoadedPrxMemory> memory;
};

class PrxImage final {
 public:
  static PrxImage parse(
      std::vector<std::uint8_t> bytes,
      RelocationDialect dialect = RelocationDialect::unspecified);
  static PrxImage from_file(
      const std::string& path,
      RelocationDialect dialect = RelocationDialect::unspecified);

  [[nodiscard]] std::uint16_t type() const noexcept;
  [[nodiscard]] std::uint32_t entry() const noexcept;
  [[nodiscard]] const std::vector<ProgramSegment>& segments() const noexcept;
  [[nodiscard]] const std::vector<Section>& sections() const noexcept;
  [[nodiscard]] const std::vector<Relocation>& relocations() const noexcept;
  [[nodiscard]] const std::vector<CompressedRelocation>&
  compressed_relocations() const noexcept;

  // Loads PT_LOAD bytes, zero-fills BSS, applies SHT_PSPREL or the explicitly
  // selected ordinary/reboot PT_PRX_RELOC2 dialect, then inventories
  // section-backed imports or the sectionless module-info export/import
  // ranges. It deliberately does not execute guest code, bind imports, or
  // patch guest stubs.
  [[nodiscard]] LoadedPrx load(std::uint32_t load_address) const;

 private:
  std::vector<std::uint8_t> file_bytes_;
  std::uint16_t type_{};
  std::uint32_t entry_{};
  std::vector<ProgramSegment> segments_;
  std::vector<Section> sections_;
  std::vector<Relocation> relocations_;
  std::vector<CompressedRelocation> compressed_relocations_;
  std::optional<std::uint32_t> module_info_file_offset_;
};

}  // namespace psprecomp::baremetal
