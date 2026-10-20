#include <psprecomp/runtime.hpp>

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace psprecomp {
namespace native_aot {
void register_generated_functions(Runtime& runtime);
}  // namespace native_aot
}

namespace {

constexpr std::uint32_t kEntry = 0x08804000U;
constexpr std::uint32_t kReturn = 0x0BADF00CU;
constexpr std::uint32_t kSentinelBase = 0xC0010000U;
constexpr std::uint32_t kImageMarker = 0x08804100U;

std::string hex(const std::uint32_t value) {
  std::ostringstream out;
  out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
  return out.str();
}

std::uint32_t read_le32(const std::vector<std::uint8_t>& image,
                        const std::size_t offset) {
  if (offset > image.size() || image.size() - offset < 4U) {
    throw std::runtime_error("ELF field is outside the image");
  }
  return static_cast<std::uint32_t>(image[offset]) |
         (static_cast<std::uint32_t>(image[offset + 1U]) << 8U) |
         (static_cast<std::uint32_t>(image[offset + 2U]) << 16U) |
         (static_cast<std::uint32_t>(image[offset + 3U]) << 24U);
}

bool load_self_authored_elf(psprecomp::Runtime& runtime,
                            const std::string& path) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  if (!input) throw std::runtime_error("cannot open guest ELF image");
  const auto end = input.tellg();
  if (end < 0 || static_cast<std::uint64_t>(end) > 64U * 1024U * 1024U) {
    throw std::runtime_error("guest ELF image is too large");
  }
  std::vector<std::uint8_t> image(static_cast<std::size_t>(end));
  input.seekg(0);
  if (!image.empty()) {
    input.read(reinterpret_cast<char*>(image.data()),
               static_cast<std::streamsize>(image.size()));
    if (!input) throw std::runtime_error("cannot read guest ELF image");
  }
  if (image.size() < 52U || image[0] != 0x7fU || image[1] != 'E' ||
      image[2] != 'L' || image[3] != 'F' || image[4] != 1U ||
      image[5] != 1U) {
    throw std::runtime_error("guest image is not a 32-bit little-endian ELF");
  }
  const auto program_offset = read_le32(image, 28U);
  const auto program_entry_size = static_cast<std::uint32_t>(image[42]) |
                                  (static_cast<std::uint32_t>(image[43]) << 8U);
  const auto program_count = static_cast<std::uint32_t>(image[44]) |
                             (static_cast<std::uint32_t>(image[45]) << 8U);
  if (program_entry_size != 32U || program_count > 64U ||
      program_offset > image.size() ||
      static_cast<std::uint64_t>(program_count) * program_entry_size >
          image.size() - program_offset) {
    throw std::runtime_error("guest ELF program table is invalid");
  }
  bool loaded = false;
  for (std::uint32_t index = 0U; index < program_count; ++index) {
    const auto header = static_cast<std::size_t>(program_offset) +
                        static_cast<std::size_t>(index) * program_entry_size;
    if (read_le32(image, header) != 1U) continue;  // PT_LOAD
    const auto file_offset = read_le32(image, header + 4U);
    const auto relative_address = read_le32(image, header + 8U);
    const auto file_size = read_le32(image, header + 16U);
    const auto memory_size = read_le32(image, header + 20U);
    if (file_size > memory_size || file_offset > image.size() ||
        static_cast<std::uint64_t>(file_size) > image.size() - file_offset) {
      throw std::runtime_error("guest ELF load segment is invalid");
    }
    if (file_size == 0U) continue;
    if (relative_address > 0xffffffffU - kEntry) {
      throw std::runtime_error("guest ELF load address overflows the smoke load base");
    }
    const auto guest_address = kEntry + relative_address;
    psprecomp::cpu::MemoryFault fault;
    if (!runtime.initialize_guest_bytes(guest_address,
                                        image.data() + file_offset,
                                        file_size, fault)) {
      throw std::runtime_error("guest ELF load segment rejected: " +
                               fault.message);
    }
    loaded = true;
  }
  if (!loaded) throw std::runtime_error("guest ELF has no file-backed PT_LOAD");
  return true;
}

void write_report(const std::string& path, const psprecomp::Runtime& runtime,
                  const psprecomp::AllegrexContext& context,
                  const std::uint32_t before, const std::uint32_t after,
                  const std::uint64_t dispatches, const bool saved_ok,
                  const bool image_loaded, const std::string& image_marker) {
  std::ofstream report(path, std::ios::binary);
  if (!report) throw std::runtime_error("cannot create smoke report");
  report << "{\"schema\":\"psprecomp.native-aot.smoke.v1\","
         << "\"backend\":\"donor-generated-aot\","
         << "\"execution\":\"actual-generated-cpp\","
         << "\"entry\":\"" << hex(kEntry) << "\","
         << "\"stop\":\"" << hex(context.pc) << "\","
         << "\"result\":\"" << hex(context.gpr[2]) << "\","
         << "\"v0\":\"" << hex(context.gpr[2]) << "\","
         << "\"heap_free_before\":" << before << ","
         << "\"heap_free_after\":" << after << ","
         << "\"heap_restored\":" << (before == after ? "true" : "false") << ","
         << "\"dispatches\":" << dispatches << ","
         << "\"image_loaded\":" << (image_loaded ? "true" : "false") << ","
         << "\"image_marker\":\"" << image_marker << "\","
         << "\"service_stop\":\"" << runtime.stop_reason() << "\","
         << "\"callee_saved_unchanged\":" << (saved_ok ? "true" : "false") << "}\n";
}

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc != 3) {
      throw std::runtime_error(
          "usage: smoke_driver <report.json> <guest.elf> | --negative <report.json>");
    }
    if (argc == 3 && std::string(argv[1]) == "--negative") {
      psprecomp::Runtime unknown_runtime;
      psprecomp::AllegrexContext unknown_context{};
      unknown_context.pc = kEntry;
      unknown_context.gpr[31] = kReturn;
      unknown_runtime.invoke_import("SysMemUserForUser", 0xDEADBEEFU,
                                    unknown_context);
      bool invalid_rejected = false;
      try {
        psprecomp::Runtime invalid_runtime;
        invalid_runtime.memory().store32(0xC8800000U, 0x12345678U);
      } catch (const std::exception&) {
        invalid_rejected = true;
      }
      std::ofstream report(argv[2], std::ios::binary);
      if (!report) throw std::runtime_error("cannot create negative report");
      report << "{\"schema\":\"psprecomp.native-aot.negative.v1\","
             << "\"unknown_nid_stopped\":"
             << (unknown_runtime.stopped() ? "true" : "false") << ","
             << "\"invalid_memory_rejected\":"
             << (invalid_rejected ? "true" : "false") << "}\n";
      return unknown_runtime.stopped() && invalid_rejected ? 0 : 2;
    }
    psprecomp::Runtime runtime;
    const bool image_loaded = load_self_authored_elf(runtime, argv[2]);
    std::string image_marker;
    for (std::uint32_t index = 0U; index < 17U; ++index) {
      image_marker.push_back(static_cast<char>(runtime.memory().load8(
          kImageMarker + index)));
    }
    if (image_marker != "SysMemUserForUser") {
      throw std::runtime_error("guest image marker was not loaded at its guest address");
    }
    psprecomp::native_aot::register_generated_functions(runtime);
    psprecomp::AllegrexContext context{};
    context.pc = kEntry;
    context.gpr[31] = kReturn;
    for (std::uint32_t index = 16U; index <= 23U; ++index) {
      context.gpr[index] = kSentinelBase + index;
    }
    const auto before = runtime.total_free_bytes();
    std::uint64_t dispatches{};
    while (context.pc != kReturn && !runtime.stopped() && dispatches < 128U) {
      if (!runtime.invoke_chained_call(context)) break;
      ++dispatches;
    }
    const auto after = runtime.total_free_bytes();
    bool saved_ok = true;
    for (std::uint32_t index = 16U; index <= 23U; ++index) {
      saved_ok = saved_ok && context.gpr[index] == kSentinelBase + index;
    }
    write_report(argv[1], runtime, context, before, after, dispatches, saved_ok,
                 image_loaded, image_marker);
    if (runtime.stopped() || context.pc != kReturn || context.gpr[2] != 0x12345678U ||
        before != after || !saved_ok) {
      return 2;
    }
    return 0;
  } catch (const std::exception& error) {
    std::ofstream report(argc >= 2 ? argv[1] : "native_aot_smoke_error.json",
                         std::ios::binary);
    report << "{\"schema\":\"psprecomp.native-aot.smoke.v1\",\"error\":\""
           << error.what() << "\"}\n";
    return 1;
  }
}
