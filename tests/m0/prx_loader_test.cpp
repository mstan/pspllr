#include "prx_loader.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <filesystem>
#include <functional>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using psprecomp::baremetal::FormatError;
using psprecomp::baremetal::PrxImage;

void check(bool condition, const std::string& message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void put16(std::vector<std::uint8_t>& bytes, std::size_t offset,
           std::uint16_t value) {
  bytes[offset] = static_cast<std::uint8_t>(value);
  bytes[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
}

void put32(std::vector<std::uint8_t>& bytes, std::size_t offset,
           std::uint32_t value) {
  bytes[offset] = static_cast<std::uint8_t>(value);
  bytes[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
  bytes[offset + 2U] = static_cast<std::uint8_t>(value >> 16U);
  bytes[offset + 3U] = static_cast<std::uint8_t>(value >> 24U);
}

std::uint32_t get32(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
  return static_cast<std::uint32_t>(bytes[offset]) |
         (static_cast<std::uint32_t>(bytes[offset + 1U]) << 8U) |
         (static_cast<std::uint32_t>(bytes[offset + 2U]) << 16U) |
         (static_cast<std::uint32_t>(bytes[offset + 3U]) << 24U);
}

struct RelocSpec {
  std::uint32_t offset;
  std::uint32_t info;
};

std::vector<std::uint8_t> make_prx(const std::vector<RelocSpec>& relocations) {
  constexpr std::size_t kData = 0x100U;
  constexpr std::size_t kRelocations = 0x140U;
  constexpr std::size_t kNames = 0x180U;
  constexpr std::size_t kSections = 0x200U;
  constexpr std::size_t kSectionCount = 4U;
  const std::string names("\0.text\0.rel.text\0.shstrtab\0", 28U);
  std::vector<std::uint8_t> bytes(kSections + kSectionCount * 40U, 0U);
  bytes[0] = 0x7fU;
  bytes[1] = 'E';
  bytes[2] = 'L';
  bytes[3] = 'F';
  bytes[4] = 1U;
  bytes[5] = 1U;
  bytes[6] = 1U;
  put16(bytes, 16U, 0xffa0U);
  put16(bytes, 18U, 8U);
  put32(bytes, 20U, 1U);
  put32(bytes, 24U, 0U);
  put32(bytes, 28U, 52U);
  put32(bytes, 32U, static_cast<std::uint32_t>(kSections));
  put16(bytes, 40U, 52U);
  put16(bytes, 42U, 32U);
  put16(bytes, 44U, 1U);
  put16(bytes, 46U, 40U);
  put16(bytes, 48U, static_cast<std::uint16_t>(kSectionCount));
  put16(bytes, 50U, 3U);

  put32(bytes, 52U, 1U);
  put32(bytes, 56U, static_cast<std::uint32_t>(kData));
  put32(bytes, 60U, 0U);
  put32(bytes, 64U, 0U);
  put32(bytes, 68U, 0x40U);
  put32(bytes, 72U, 0x80U);
  put32(bytes, 76U, 5U);
  put32(bytes, 80U, 0x10U);

  std::copy(names.begin(), names.end(), bytes.begin() + static_cast<std::ptrdiff_t>(kNames));
  for (std::size_t i = 0; i < relocations.size(); ++i) {
    put32(bytes, kRelocations + i * 8U, relocations[i].offset);
    put32(bytes, kRelocations + i * 8U + 4U, relocations[i].info);
  }

  const std::size_t text = kSections + 40U;
  put32(bytes, text, 1U);
  put32(bytes, text + 4U, 1U);
  put32(bytes, text + 8U, 6U);
  put32(bytes, text + 12U, 0U);
  put32(bytes, text + 16U, static_cast<std::uint32_t>(kData));
  put32(bytes, text + 20U, 0x40U);
  put32(bytes, text + 32U, 4U);

  const std::size_t rel = kSections + 80U;
  put32(bytes, rel, 7U);
  put32(bytes, rel + 4U, 0x700000a0U);
  put32(bytes, rel + 16U, static_cast<std::uint32_t>(kRelocations));
  put32(bytes, rel + 20U, static_cast<std::uint32_t>(relocations.size() * 8U));
  put32(bytes, rel + 28U, 1U);
  put32(bytes, rel + 32U, 4U);
  put32(bytes, rel + 36U, 8U);

  const std::size_t shstrtab = kSections + 120U;
  put32(bytes, shstrtab, 17U);
  put32(bytes, shstrtab + 4U, 3U);
  put32(bytes, shstrtab + 16U, static_cast<std::uint32_t>(kNames));
  put32(bytes, shstrtab + 20U, static_cast<std::uint32_t>(names.size()));
  put32(bytes, shstrtab + 32U, 1U);
  return bytes;
}

void expect_format_error(const std::function<void()>& operation,
                         const std::string& description) {
  try {
    operation();
  } catch (const FormatError&) {
    return;
  }
  throw std::runtime_error("expected FormatError for " + description);
}

void test_icache_fixture() {
  const auto image = PrxImage::from_file(PSP_ICACHE_PRX);
  check(image.type() == 0xffa0U, "icache must be a PSP PRX");
  check(image.entry() == 0xacU, "icache entry changed from local corpus evidence");
  check(image.segments().size() == 1U, "icache must have one PT_LOAD");
  const auto& segment = image.segments().front();
  check(segment.file_offset == 0x60U, "unexpected icache PT_LOAD offset");
  check(segment.file_size == 0x14e84U, "unexpected icache PT_LOAD filesz");
  check(segment.memory_size == 0x1c388U, "unexpected icache PT_LOAD memsz");

  std::ifstream expected_stream(PSP_ICACHE_EXPECTED, std::ios::binary);
  const std::string expected(std::istreambuf_iterator<char>(expected_stream), {});
  check(expected == "1\n2", "icache corpus oracle bytes changed");
  check(expected + "\n" == "1\n2\n",
        "icache line-normalized hardware oracle must be exact");

  const auto loaded = image.load(0x08804000U);
  check(loaded.entry == 0x088040acU, "icache runtime entry is incorrect");
  check(loaded.segments.size() == 1U, "icache load plan changed segment count");
  check(loaded.segments.front().runtime_address == 0x08804000U,
        "icache load address is incorrect");
  check(loaded.segments.front().bytes.size() == 0x1c388U,
        "icache BSS was not represented");
  check(std::all_of(loaded.segments.front().bytes.begin() + 0x14e84,
                    loaded.segments.front().bytes.end(),
                    [](std::uint8_t byte) { return byte == 0U; }),
        "icache BSS is not zero-filled");
  check(!loaded.imports.empty(), "icache import inventory is empty");
}

void test_relocations() {
  const std::vector<RelocSpec> relocations{
      {0U, 1U}, {4U, 2U}, {8U, 4U}, {12U, 5U},
      {16U, 5U}, {20U, 6U}, {24U, 7U}};
  auto bytes = make_prx(relocations);
  put32(bytes, 0x100U, 0x24010004U);
  put32(bytes, 0x104U, 0x20U);
  put32(bytes, 0x108U, 0x08000004U);
  put32(bytes, 0x10cU, 0x3c010000U);
  put32(bytes, 0x110U, 0x3c020001U);
  put32(bytes, 0x114U, 0x2421fffcU);
  put32(bytes, 0x118U, 0x24020077U);
  const auto image = PrxImage::parse(std::move(bytes));
  check(image.relocations().size() == relocations.size(), "relocation inventory mismatch");
  const auto loaded = image.load(0x08804000U);
  const auto& data = loaded.segments.front().bytes;
  check(get32(data, 0U) == 0x24014004U, "R_MIPS_16 failed");
  check(get32(data, 4U) == 0x08804020U, "R_MIPS_32 failed");
  check(get32(data, 8U) == 0x0a201004U, "R_MIPS_26 failed");
  check(get32(data, 12U) == 0x3c010880U, "first deferred HI16 failed");
  check(get32(data, 16U) == 0x3c020881U, "second deferred HI16 failed");
  check(get32(data, 20U) == 0x24213ffcU, "R_MIPS_LO16 failed");
  check(get32(data, 24U) == 0x24020077U, "PSP-ignored GPREL16 changed data");
}

void test_relocation_program_header_indices() {
  auto bytes = make_prx({{0U, 0x00020002U}});
  bytes.resize(0x300U, 0U);
  put16(bytes, 44U, 3U);

  // Keep a non-load header between the two PT_LOAD entries. PSP r_info
  // refers to the original program-header index, so address segment 2 must
  // map to the second loaded segment rather than be rejected as compact index
  // 2.
  put32(bytes, 84U, 4U);
  put32(bytes, 116U, 1U);
  put32(bytes, 120U, 0x2c0U);
  put32(bytes, 124U, 0x1000U);
  put32(bytes, 132U, 0x10U);
  put32(bytes, 136U, 0x20U);
  put32(bytes, 140U, 5U);
  put32(bytes, 144U, 0x10U);
  put32(bytes, 0x100U, 0x20U);

  const auto image = PrxImage::parse(std::move(bytes));
  check(image.segments().size() == 2U, "non-load header changed PT_LOAD count");
  check(image.segments()[0].program_header_index == 0U,
        "first PT_LOAD lost its program-header index");
  check(image.segments()[1].program_header_index == 2U,
        "second PT_LOAD lost its program-header index");
  const auto loaded = image.load(0x08804000U);
  check(get32(loaded.segments[0].bytes, 0U) == 0x08805020U,
        "relocation did not use original program-header index 2");
}

void test_cpu_corpus_loads() {
  const std::filesystem::path root(PSP_CPU_CORPUS);
  check(std::filesystem::is_directory(root), "CPU corpus directory is absent");
  std::vector<std::filesystem::path> programs;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".prx") {
      continue;
    }
    auto oracle = entry.path();
    oracle.replace_extension(".expected");
    if (std::filesystem::is_regular_file(oracle)) {
      programs.push_back(entry.path());
    }
  }
  std::sort(programs.begin(), programs.end());
  check(programs.size() >= 10U, "CPU corpus discovery found too few explicit pairs");
  for (const auto& program : programs) {
    const auto image = PrxImage::from_file(program.string());
    const auto loaded = image.load(0x08804000U);
    check(!loaded.segments.empty(), "CPU corpus PRX produced no loaded segments");
  }
}

void test_negative_mutations() {
  {
    auto bytes = make_prx({});
    put32(bytes, 28U, 0xfffffff0U);
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "program table bounds");
  }
  {
    auto bytes = make_prx({});
    put32(bytes, 68U, 0x81U);
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "PT_LOAD filesz greater than memsz");
  }
  {
    auto bytes = make_prx({});
    put16(bytes, 44U, 2U);
    put32(bytes, 84U, 1U);
    put32(bytes, 88U, 0x110U);
    put32(bytes, 92U, 0x10U);
    put32(bytes, 100U, 0x10U);
    put32(bytes, 104U, 0x20U);
    put32(bytes, 108U, 5U);
    put32(bytes, 112U, 0x10U);
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "overlapping PT_LOAD ranges");
  }
  {
    auto bytes = make_prx({{0x50U, 2U}});
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "relocation target section bounds");
  }
  {
    auto bytes = make_prx({{0U, 2U}});
    put32(bytes, 0x200U + 80U + 16U, 0x110U);
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "overlapping section file ranges");
  }
  {
    auto bytes = make_prx({{0U, 0x00000102U}});
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "relocation segment index");
  }
  {
    auto bytes = make_prx({{0U, 0x00010002U}});
    put16(bytes, 44U, 2U);
    put32(bytes, 84U, 4U);
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "relocation address reference to non-PT_LOAD header");
  }
  {
    auto bytes = make_prx({{0U, 0x00000102U}});
    put16(bytes, 44U, 2U);
    put32(bytes, 84U, 4U);
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "relocation offset reference to non-PT_LOAD header");
  }
  {
    const auto image = PrxImage::parse(make_prx({}));
    expect_format_error([&image] { static_cast<void>(image.load(0xffffffc0U)); },
                        "loaded PT_LOAD runtime range overflow");
    const auto edge = image.load(0xffffff80U);
    check(edge.segments.front().runtime_address == 0xffffff80U &&
              edge.segments.front().bytes.size() == 0x80U,
          "loaded PT_LOAD ending exactly at 2^32 was rejected");
  }
  {
    const auto image = PrxImage::parse(make_prx({{0U, 5U}}));
    expect_format_error([&image] { static_cast<void>(image.load(0x08804000U)); },
                        "unpaired HI16");
  }
  {
    const auto image = PrxImage::parse(make_prx({{0U, 3U}}));
    expect_format_error([&image] { static_cast<void>(image.load(0x08804000U)); },
                        "unsupported REL32");
  }
}

}  // namespace

int main() {
  try {
    test_icache_fixture();
    test_relocations();
    test_relocation_program_header_indices();
    test_cpu_corpus_loads();
    test_negative_mutations();
    std::cout << "PRX loader tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
