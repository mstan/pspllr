#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "scanout.hpp"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace pcpu = psprecomp::cpu;
namespace pdisplay = psprecomp::display;
namespace pmem = psprecomp::memory;

constexpr std::uint32_t kProgramPhysicalAddress =
    pmem::kMainRamPhysicalBase + 0x1000U;
constexpr std::uint32_t kUncachedVramAddress =
    pmem::kVramPhysicalBase | 0x40000000U;
constexpr std::uint32_t kPixelCount =
    pdisplay::kPspVisibleWidth * pdisplay::kPspVisibleHeight;
constexpr std::uint32_t kInitialPixel = 0xff000000U;
constexpr std::int16_t kPixelIncrement = 0x0101;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

constexpr std::uint32_t addiu(const std::uint8_t rt,
                              const std::uint8_t rs,
                              const std::int16_t immediate) {
  return 0x24000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t sw(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0xac000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bne(const std::uint8_t rs, const std::uint8_t rt,
                            const std::int16_t immediate) {
  return 0x14000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

void append_word(std::vector<std::uint8_t>& bytes,
                 const std::uint32_t word) {
  for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
    bytes.push_back(static_cast<std::uint8_t>(word >> shift));
  }
}

std::uint64_t fnv1a64(const std::vector<std::uint8_t>& bytes) {
  std::uint64_t hash = UINT64_C(14695981039346656037);
  for (const auto byte : bytes) {
    hash ^= static_cast<std::uint64_t>(byte);
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

std::vector<std::uint8_t> framebuffer_program() {
  std::vector<std::uint8_t> bytes;
  bytes.reserve(6U * sizeof(std::uint32_t));
  append_word(bytes, sw(9U, 8U, 0));
  append_word(bytes, addiu(8U, 8U, 4));
  append_word(bytes, addiu(9U, 9U, kPixelIncrement));
  append_word(bytes, addiu(10U, 10U, -1));
  append_word(bytes, bne(10U, 0U, -5));
  append_word(bytes, 0U);
  return bytes;
}

std::vector<std::uint8_t> run_guest_framebuffer_writer() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile);
  pcpu::MemoryFault fault;
  const auto program = framebuffer_program();
  check(memory.device_write_bytes(kProgramPhysicalAddress, program, fault),
        fault.message);

  pcpu::CpuState state(pcpu::CoreId::Main, kProgramPhysicalAddress);
  state.write_gpr(8U, kUncachedVramAddress);
  state.write_gpr(9U, kInitialPixel);
  state.write_gpr(10U, kPixelCount);
  pcpu::Interpreter interpreter;
  constexpr std::uint64_t kInstructionsPerPixel = 6U;
  for (std::uint64_t step = 0U;
       step < static_cast<std::uint64_t>(kPixelCount) *
                  kInstructionsPerPixel;
       ++step) {
    check(interpreter.step(state, memory).status ==
              pcpu::StepStatus::Retired,
          "guest framebuffer writer faulted");
  }
  check(state.read_gpr(8U) ==
            kUncachedVramAddress + kPixelCount * sizeof(std::uint32_t) &&
            state.read_gpr(10U) == 0U,
        "guest framebuffer writer did not retire the exact loop extent");

  std::uint32_t first = 0U;
  std::uint32_t last = 0U;
  check(memory.device_read(pmem::kVramPhysicalBase, 4U, first, fault) &&
            memory.device_read(
                pmem::kVramPhysicalBase +
                    (kPixelCount - 1U) * sizeof(std::uint32_t),
                4U, last, fault),
        fault.message);
  check(first == kInitialPixel &&
            last == kInitialPixel +
                        (kPixelCount - 1U) *
                            static_cast<std::uint32_t>(kPixelIncrement),
        "guest framebuffer endpoints differ from the executed color sequence");

  const auto& vram = memory.physical_vram();
  for (std::uint32_t pixel = 0U; pixel < kPixelCount; ++pixel) {
    const auto offset = static_cast<std::size_t>(pixel) * 4U;
    const auto actual = static_cast<std::uint32_t>(vram[offset]) |
                        (static_cast<std::uint32_t>(vram[offset + 1U])
                         << 8U) |
                        (static_cast<std::uint32_t>(vram[offset + 2U])
                         << 16U) |
                        (static_cast<std::uint32_t>(vram[offset + 3U])
                         << 24U);
    const auto expected =
        kInitialPixel + pixel * static_cast<std::uint32_t>(kPixelIncrement);
    if (actual != expected) {
      throw std::runtime_error(
          "guest framebuffer differs from the exact all-pixel oracle");
    }
  }
  pdisplay::FramebufferDescriptor descriptor;
  const auto ppm = pdisplay::encode_binary_ppm(
      {vram.data(), vram.size()}, descriptor);
  check(ppm == pdisplay::encode_binary_ppm(
                   {vram.data(), vram.size()}, descriptor),
        "guest framebuffer scanout is not byte deterministic");
  constexpr std::size_t kPpmHeaderBytes = 15U;
  check(ppm.size() == kPpmHeaderBytes +
                          static_cast<std::size_t>(kPixelCount) * 3U,
        "guest framebuffer PPM has the wrong exact extent");
  for (std::uint32_t pixel = 0U; pixel < kPixelCount; ++pixel) {
    const auto expected =
        kInitialPixel + pixel * static_cast<std::uint32_t>(kPixelIncrement);
    const auto output = kPpmHeaderBytes +
                        static_cast<std::size_t>(pixel) * 3U;
    if (ppm[output] != static_cast<std::uint8_t>(expected) ||
        ppm[output + 1U] != static_cast<std::uint8_t>(expected >> 8U) ||
        ppm[output + 2U] != static_cast<std::uint8_t>(expected >> 16U)) {
      throw std::runtime_error(
          "scanout differs from the exact all-pixel output oracle");
    }
  }
  check(fnv1a64(ppm) == UINT64_C(0x78f6db123da104c9),
        "guest framebuffer diagnostic hash changed");
  return ppm;
}

void write_output(const std::string& path,
                  const std::vector<std::uint8_t>& bytes) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  check(output.good(), "could not open requested PPM output");
  output.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  check(output.good(), "could not write complete PPM output");
}

}  // namespace

int main(const int argc, const char* const argv[]) {
  try {
    check(argc == 1 || argc == 2,
          "usage: psprecomp-display-pipeline-test [output.ppm]");
    const auto ppm = run_guest_framebuffer_writer();
    if (argc == 2) write_output(argv[1], ppm);
    std::cout << "display pipeline tests passed; ppm_bytes=" << ppm.size()
              << "; fnv1a64=0x" << std::hex << fnv1a64(ppm) << '\n';
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "display pipeline test failed: " << exception.what()
              << '\n';
    return EXIT_FAILURE;
  }
}
