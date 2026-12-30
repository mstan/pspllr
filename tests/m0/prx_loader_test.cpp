#include "prx_loader.hpp"
#include "prx_linker.hpp"
#include "prx_registry.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <filesystem>
#include <functional>
#include <iostream>
#include <iomanip>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using psprecomp::baremetal::FormatError;
using psprecomp::baremetal::FunctionLinkStatus;
using psprecomp::baremetal::FunctionClientRegistrationStatus;
using psprecomp::baremetal::GuestSyscallTable;
using psprecomp::baremetal::LibraryPrivilege;
using psprecomp::baremetal::LoadCoreBootSeedInputs;
using psprecomp::baremetal::LoadCoreCacheUpdate;
using psprecomp::baremetal::LoadCoreCacheUpdateKind;
using psprecomp::baremetal::LoadCoreCacheUpdateSink;
using psprecomp::baremetal::LoadCoreCountSource;
using psprecomp::baremetal::LoadedPrx;
using psprecomp::baremetal::LoadedSegment;
using psprecomp::baremetal::PrxImage;
using psprecomp::baremetal::RelocationDialect;
using psprecomp::baremetal::ResidentLibrary;
using psprecomp::baremetal::ResidentRegistrationStatus;
using psprecomp::baremetal::ResidentReleaseStatus;
using psprecomp::baremetal::ResidentRegistry;
using psprecomp::baremetal::SyscallCountSamples;
using psprecomp::baremetal::VariableRelocationMode;
using psprecomp::baremetal::VariableRelocationStatus;
using psprecomp::baremetal::apply_prepared_variable_relocations;
using psprecomp::baremetal::encode_direct_jump;
using psprecomp::baremetal::encode_syscall;
using psprecomp::baremetal::link_function_imports;
using psprecomp::baremetal::loadcore_boot_random;
using psprecomp::baremetal::loadcore_syscall_seed;
using psprecomp::baremetal::prepare_variable_relocations;
using psprecomp::baremetal::resident_library_hash;

static_assert(!std::is_copy_constructible_v<ResidentRegistry>);
static_assert(!std::is_copy_assignable_v<ResidentRegistry>);
static_assert(!std::is_move_constructible_v<ResidentRegistry>);
static_assert(!std::is_move_assignable_v<ResidentRegistry>);

void check(bool condition, const std::string& message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

class ScriptedCountSource final : public LoadCoreCountSource {
 public:
  explicit ScriptedCountSource(std::vector<std::uint32_t> samples)
      : samples_(std::move(samples)) {}

  [[nodiscard]] std::uint32_t read_count() noexcept override {
    if (reads_ == samples_.size()) {
      overread_ = true;
      return 0U;
    }
    return samples_[reads_++];
  }

  [[nodiscard]] std::size_t reads() const noexcept { return reads_; }
  [[nodiscard]] bool overread() const noexcept { return overread_; }

 private:
  std::vector<std::uint32_t> samples_;
  std::size_t reads_{};
  bool overread_{};
};

class CatchingReentrantCountSource final : public LoadCoreCountSource {
 public:
  void set_operation(std::function<void()> operation) {
    operation_ = std::move(operation);
  }

  [[nodiscard]] std::uint32_t read_count() noexcept override {
    ++reads_;
    if (reads_ == 2U && operation_) {
      try {
        operation_();
      } catch (const FormatError&) {
        rejected_ = true;
      } catch (...) {
        unexpected_failure_ = true;
      }
    }
    return reads_ == 1U ? 2U : 5U;
  }

  [[nodiscard]] std::size_t reads() const noexcept { return reads_; }
  [[nodiscard]] bool rejected() const noexcept { return rejected_; }
  [[nodiscard]] bool unexpected_failure() const noexcept {
    return unexpected_failure_;
  }

 private:
  std::function<void()> operation_;
  std::size_t reads_{};
  bool rejected_{};
  bool unexpected_failure_{};
};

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

std::uint32_t get_runtime32(const LoadedPrx& image, std::uint32_t address) {
  for (const auto& segment : image.segments) {
    if (address >= segment.runtime_address) {
      const auto offset = static_cast<std::size_t>(address - segment.runtime_address);
      if (offset <= segment.bytes.size() && segment.bytes.size() - offset >= 4U) {
        return get32(segment.bytes, offset);
      }
    }
  }
  throw std::runtime_error("runtime read is outside loaded image");
}

class RecordingCacheUpdates final : public LoadCoreCacheUpdateSink {
 public:
  RecordingCacheUpdates() {
    events.reserve(64U);
    observed_words.reserve(64U);
  }

  void update(LoadCoreCacheUpdate event) noexcept override {
    events.push_back(event);
    if (observed_image != nullptr && event.address != 0U && event.size >= 4U) {
      observed_words.push_back(get_runtime32(*observed_image, event.address));
    }
  }

  void clear() noexcept {
    events.clear();
    observed_words.clear();
    observed_image = nullptr;
  }

  std::vector<LoadCoreCacheUpdate> events;
  std::vector<std::uint32_t> observed_words;
  const LoadedPrx* observed_image{};
};

class ReentrantCacheUpdates final : public LoadCoreCacheUpdateSink {
 public:
  void update(LoadCoreCacheUpdate) noexcept override {
    attempted = true;
    try {
      static_cast<void>(registry->register_library(
          probe, LibraryPrivilege::kernel));
    } catch (const FormatError&) {
      rejected = true;
    } catch (...) {
      unexpected_error = true;
    }
  }

  ResidentRegistry* registry{};
  psprecomp::baremetal::ExportLibrary probe;
  bool attempted{};
  bool rejected{};
  bool unexpected_error{};
};

void check_cache_update(const LoadCoreCacheUpdate& event,
                        LoadCoreCacheUpdateKind kind,
                        std::uint32_t address, std::uint32_t size,
                        const std::string& message) {
  check(event.kind == kind && event.address == address && event.size == size,
        message);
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

std::vector<std::uint8_t> rel2_prefix() {
  return {
      0U, 0U, 3U, 3U,
      // Both table sizes include their size byte. This parser deliberately
      // rejects index zero as a strict canonicalization policy.
      8U, 0U, 1U, 3U, 5U, 9U, 0x11U, 0x13U,
      8U, 1U, 2U, 3U, 4U, 5U, 6U, 7U,
  };
}

std::vector<std::uint8_t> reboot_rel2_prefix() {
  return {
      0U, 0U, 3U, 3U,
      8U, 0U, 1U, 3U, 5U, 9U, 0x11U, 0x13U,
      // Reboot's raw types 4,5,1,6,7,2,3 map to ordinary operations
      // R16,R32,R26,HI16,LO16,J26,JAL26 respectively.
      8U, 4U, 5U, 1U, 6U, 7U, 2U, 3U,
  };
}

void append16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
  bytes.push_back(static_cast<std::uint8_t>(value));
  bytes.push_back(static_cast<std::uint8_t>(value >> 8U));
}

void append32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
  bytes.push_back(static_cast<std::uint8_t>(value));
  bytes.push_back(static_cast<std::uint8_t>(value >> 8U));
  bytes.push_back(static_cast<std::uint8_t>(value >> 16U));
  bytes.push_back(static_cast<std::uint8_t>(value >> 24U));
}

std::uint16_t rel2_command(std::uint8_t flag_index, std::uint8_t segment,
                           std::uint8_t type_index, std::int16_t delta) {
  const auto encoded_delta = static_cast<std::uint16_t>(delta) & 0x01ffU;
  return static_cast<std::uint16_t>(flag_index | (segment << 3U) |
                                    (type_index << 4U) |
                                    (encoded_delta << 7U));
}

std::vector<std::uint8_t> make_rel2_prx(
    const std::vector<std::uint8_t>& rel2) {
  constexpr std::size_t kFirstData = 0x100U;
  constexpr std::size_t kSecondData = 0x140U;
  constexpr std::size_t kRel2Data = 0x180U;
  std::vector<std::uint8_t> bytes(kRel2Data + rel2.size(), 0U);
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
  put32(bytes, 32U, 0U);
  put16(bytes, 40U, 52U);
  put16(bytes, 42U, 32U);
  put16(bytes, 44U, 3U);
  put16(bytes, 46U, 0U);
  put16(bytes, 48U, 0U);
  put16(bytes, 50U, 0U);

  put32(bytes, 52U, 1U);
  put32(bytes, 56U, static_cast<std::uint32_t>(kFirstData));
  put32(bytes, 60U, 0U);
  put32(bytes, 68U, 0x40U);
  put32(bytes, 72U, 0x40U);
  put32(bytes, 76U, 5U);
  put32(bytes, 80U, 0x10U);

  put32(bytes, 84U, 1U);
  put32(bytes, 88U, static_cast<std::uint32_t>(kSecondData));
  put32(bytes, 92U, 0x1000U);
  put32(bytes, 100U, 0x20U);
  put32(bytes, 104U, 0x20U);
  put32(bytes, 108U, 6U);
  put32(bytes, 112U, 0x10U);

  put32(bytes, 116U, 0x700000a1U);
  put32(bytes, 120U, static_cast<std::uint32_t>(kRel2Data));
  put32(bytes, 132U, static_cast<std::uint32_t>(rel2.size()));
  put32(bytes, 144U, 0x10U);
  std::copy(rel2.begin(), rel2.end(),
            bytes.begin() + static_cast<std::ptrdiff_t>(kRel2Data));
  return bytes;
}

std::vector<std::uint8_t> make_module_info_rel2_prx() {
  constexpr std::uint32_t kBase = 0x08804000U;
  constexpr std::size_t kData = 0x100U;
  constexpr std::size_t kRel2 = 0x480U;
  const auto rel2 = rel2_prefix();
  std::vector<std::uint8_t> bytes(kRel2 + rel2.size(), 0U);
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
  put32(bytes, 28U, 52U);
  put16(bytes, 40U, 52U);
  put16(bytes, 42U, 32U);
  put16(bytes, 44U, 2U);

  put32(bytes, 52U, 1U);
  put32(bytes, 56U, static_cast<std::uint32_t>(kData));
  put32(bytes, 60U, 0U);
  put32(bytes, 64U, 0x80000100U);
  put32(bytes, 68U, 0x300U);
  put32(bytes, 72U, 0x300U);
  put32(bytes, 76U, 7U);
  put32(bytes, 80U, 0x10U);
  put32(bytes, 84U, 0x700000a1U);
  put32(bytes, 88U, static_cast<std::uint32_t>(kRel2));
  put32(bytes, 100U, static_cast<std::uint32_t>(rel2.size()));
  put32(bytes, 112U, 0x10U);
  std::copy(rel2.begin(), rel2.end(),
            bytes.begin() + static_cast<std::ptrdiff_t>(kRel2));

  put16(bytes, kData, 0x1007U);
  bytes[kData + 2U] = 8U;
  bytes[kData + 3U] = 1U;
  const std::string module_name = "synthetic_module";
  std::copy(module_name.begin(), module_name.end(),
            bytes.begin() + static_cast<std::ptrdiff_t>(kData + 4U));
  put32(bytes, kData + 32U, kBase + 0x200U);
  put32(bytes, kData + 36U, kBase + 0x40U);
  put32(bytes, kData + 40U, kBase + 0x64U);
  put32(bytes, kData + 44U, kBase + 0x80U);
  put32(bytes, kData + 48U, kBase + 0x98U);

  // Anonymous len-4 syslib export: one function and one variable.
  put16(bytes, kData + 0x46U, 0x8000U);
  bytes[kData + 0x48U] = 4U;
  bytes[kData + 0x49U] = 1U;
  put16(bytes, kData + 0x4aU, 1U);
  put32(bytes, kData + 0x4cU, kBase + 0x100U);
  // Named len-5 export: one function and an alternate-count variable.
  put32(bytes, kData + 0x50U, kBase + 0x180U);
  put16(bytes, kData + 0x54U, 0x11U);
  put16(bytes, kData + 0x56U, 1U);
  bytes[kData + 0x58U] = 5U;
  put16(bytes, kData + 0x5aU, 1U);
  put32(bytes, kData + 0x5cU, kBase + 0x110U);
  put16(bytes, kData + 0x60U, 1U);

  // One len-6 import with one function and one variable.
  put32(bytes, kData + 0x80U, kBase + 0x190U);
  put16(bytes, kData + 0x84U, 0x11U);
  put16(bytes, kData + 0x86U, 1U);
  bytes[kData + 0x88U] = 6U;
  bytes[kData + 0x89U] = 1U;
  put16(bytes, kData + 0x8aU, 1U);
  put32(bytes, kData + 0x8cU, kBase + 0x1a0U);
  put32(bytes, kData + 0x90U, kBase + 0x1b0U);
  put32(bytes, kData + 0x94U, kBase + 0x1c0U);

  put32(bytes, kData + 0x100U, 0x11111111U);
  put32(bytes, kData + 0x104U, 0x22222222U);
  put32(bytes, kData + 0x108U, kBase + 0x220U);
  put32(bytes, kData + 0x10cU, kBase + 0x224U);
  put32(bytes, kData + 0x110U, 0x33333333U);
  put32(bytes, kData + 0x114U, 0x66666666U);
  put32(bytes, kData + 0x118U, kBase + 0x228U);
  put32(bytes, kData + 0x11cU, kBase + 0x22cU);
  const std::string export_name = "SyntheticExport";
  std::copy(export_name.begin(), export_name.end(),
            bytes.begin() + static_cast<std::ptrdiff_t>(kData + 0x180U));
  const std::string import_name = "SyntheticImport";
  std::copy(import_name.begin(), import_name.end(),
            bytes.begin() + static_cast<std::ptrdiff_t>(kData + 0x190U));
  put32(bytes, kData + 0x1a0U, 0x44444444U);
  // This adjacent word is deliberately not the variable NID. Variable NIDs
  // live in the SceVariableStub table, not after the function NID table.
  put32(bytes, kData + 0x1a4U, 0xaaaaaaaaU);
  put32(bytes, kData + 0x1b0U, 0x03e00008U);
  put32(bytes, kData + 0x1b4U, 0U);
  put32(bytes, kData + 0x1c0U, kBase + 0x230U);
  put32(bytes, kData + 0x1c4U, 0x55555555U);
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

#ifdef PSP_FIRMWARE_REBOOT_01G
void test_reboot_boot_random_oracle() {
  std::ifstream stream(PSP_FIRMWARE_REBOOT_01G, std::ios::binary);
  check(stream.good(), "could not open locked reboot_01g oracle");
  const std::vector<std::uint8_t> bytes(
      std::istreambuf_iterator<char>(stream), {});
  check(!stream.bad() && bytes.size() > 0x51a3U,
        "locked reboot_01g oracle is truncated");
  check(get32(bytes, 0x2ae4U) == 0x40154800U &&
            get32(bytes, 0x2ae8U) == 0x02952821U &&
            get32(bytes, 0x5150U) == 0xae150064U &&
            get32(bytes, 0x51a0U) == 0xae550030U,
        "reboot a3/Count producer or SysMem handoff instructions changed");
}
#endif

#if defined(PSP_FIRMWARE_THREADMAN) || defined(PSP_FIRMWARE_FLASH0)
std::uint32_t rotate_right(std::uint32_t value, unsigned int count) {
  return (value >> count) | (value << (32U - count));
}

std::string sha256(const std::vector<std::uint8_t>& input) {
  static constexpr std::array<std::uint32_t, 64> kRound{{
      0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
      0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
      0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
      0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
      0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
      0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
      0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
      0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
      0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
      0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
      0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
      0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
      0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
      0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
      0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
      0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
  }};
  std::array<std::uint32_t, 8> hash{{
      0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
      0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
  }};
  std::vector<std::uint8_t> message = input;
  const std::uint64_t bit_length = static_cast<std::uint64_t>(message.size()) * 8U;
  message.push_back(0x80U);
  while ((message.size() & 63U) != 56U) {
    message.push_back(0U);
  }
  for (unsigned int shift = 56U;; shift -= 8U) {
    message.push_back(static_cast<std::uint8_t>(bit_length >> shift));
    if (shift == 0U) {
      break;
    }
  }

  for (std::size_t block = 0; block < message.size(); block += 64U) {
    std::array<std::uint32_t, 64> words{};
    for (std::size_t i = 0; i < 16U; ++i) {
      const std::size_t at = block + i * 4U;
      words[i] = (static_cast<std::uint32_t>(message[at]) << 24U) |
                 (static_cast<std::uint32_t>(message[at + 1U]) << 16U) |
                 (static_cast<std::uint32_t>(message[at + 2U]) << 8U) |
                 static_cast<std::uint32_t>(message[at + 3U]);
    }
    for (std::size_t i = 16U; i < words.size(); ++i) {
      const std::uint32_t s0 = rotate_right(words[i - 15U], 7U) ^
                               rotate_right(words[i - 15U], 18U) ^
                               (words[i - 15U] >> 3U);
      const std::uint32_t s1 = rotate_right(words[i - 2U], 17U) ^
                               rotate_right(words[i - 2U], 19U) ^
                               (words[i - 2U] >> 10U);
      words[i] = words[i - 16U] + s0 + words[i - 7U] + s1;
    }
    std::uint32_t a = hash[0];
    std::uint32_t b = hash[1];
    std::uint32_t c = hash[2];
    std::uint32_t d = hash[3];
    std::uint32_t e = hash[4];
    std::uint32_t f = hash[5];
    std::uint32_t g = hash[6];
    std::uint32_t h = hash[7];
    for (std::size_t i = 0; i < words.size(); ++i) {
      const std::uint32_t sum1 = rotate_right(e, 6U) ^ rotate_right(e, 11U) ^
                                 rotate_right(e, 25U);
      const std::uint32_t choose = (e & f) ^ (~e & g);
      const std::uint32_t temp1 = h + sum1 + choose + kRound[i] + words[i];
      const std::uint32_t sum0 = rotate_right(a, 2U) ^ rotate_right(a, 13U) ^
                                 rotate_right(a, 22U);
      const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
      const std::uint32_t temp2 = sum0 + majority;
      h = g;
      g = f;
      f = e;
      e = d + temp1;
      d = c;
      c = b;
      b = a;
      a = temp1 + temp2;
    }
    hash[0] += a;
    hash[1] += b;
    hash[2] += c;
    hash[3] += d;
    hash[4] += e;
    hash[5] += f;
    hash[6] += g;
    hash[7] += h;
  }
  std::ostringstream result;
  result << std::hex << std::setfill('0');
  for (const auto word : hash) {
    result << std::setw(8) << word;
  }
  return result.str();
}
#endif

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

#ifdef PSP_FIRMWARE_THREADMAN
void test_threadman_rel2_oracle() {
  const auto image = PrxImage::from_file(
      PSP_FIRMWARE_THREADMAN, RelocationDialect::loadcore);
  check(image.sections().empty(), "threadman firmware image gained a section table");
  check(image.segments().size() == 2U, "threadman PT_LOAD count changed");
  check(image.compressed_relocations().size() == 4215U,
        "threadman REL2 relocation count changed");
  const auto loaded = image.load(0x88000000U);
  check(loaded.entry == 0x88011f68U, "threadman relocated entry changed");
  check(loaded.module_info.has_value() &&
            loaded.module_info->runtime_address == 0x8801891cU &&
            loaded.module_info->attributes == 0x1007U &&
            loaded.module_info->version == 0x0108U &&
            loaded.module_info->name == "sceThreadManager" &&
            loaded.exports.size() == 3U && loaded.imports.size() == 7U,
        "threadman relocated module-info inventory changed");
  const auto interrupt = std::find_if(
      loaded.imports.begin(), loaded.imports.end(),
      [](const psprecomp::baremetal::ImportLibrary& library) {
        return library.name == "InterruptManagerForKernel";
      });
  check(interrupt != loaded.imports.end() &&
            interrupt->function_nids.size() == 16U &&
            interrupt->variable_nids ==
                std::vector<std::uint32_t>{0x201a1a19U} &&
            interrupt->variable_stubs == 0x8801958cU,
        "threadman variable import did not use SceVariableStub NID layout");
  check(sha256(loaded.segments[0].bytes) ==
            "f661870ad84428a1e8903f16ec93823519cdf76503d568211e109dbb5a4dc95b",
        "threadman relocated segment 0 differs from the independent oracle");
  check(sha256(loaded.segments[1].bytes) ==
            "3d704fff3b1573885e640e2e1e0288bbb2bbf24939786dc1cbc4290ef3709b2a",
        "threadman relocated segment 1 differs from the independent oracle");
  std::vector<std::uint8_t> combined = loaded.segments[0].bytes;
  combined.insert(combined.end(), loaded.segments[1].bytes.begin(),
                  loaded.segments[1].bytes.end());
  check(sha256(combined) ==
            "857f8434464766a6bfd3be6df08c2d6427c86415a886129432a9122ce361a6b1",
        "threadman combined relocated image differs from the independent oracle");
}
#endif

#ifdef PSP_FIRMWARE_FLASH0
std::vector<std::uint8_t> read_binary_file(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  check(stream.good(), "could not open firmware oracle: " + path.string());
  std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>(stream), {});
  check(!stream.bad(), "could not read firmware oracle: " + path.string());
  return bytes;
}

void test_reboot_rel2_firmware_oracles() {
  const std::filesystem::path root(PSP_FIRMWARE_FLASH0);
  const auto sysmem_image = PrxImage::from_file(
      (root / "kd/sysmem.prx").string(), RelocationDialect::reboot);
  const auto loadcore_image = PrxImage::from_file(
      (root / "kd/loadcore.prx").string(), RelocationDialect::reboot);
  check(sysmem_image.compressed_relocations().size() == 2952U &&
            loadcore_image.compressed_relocations().size() == 1341U,
        "reboot REL2 relocation counts changed");
  std::array<std::size_t, 8U> sysmem_types{};
  std::array<std::size_t, 8U> loadcore_types{};
  for (const auto& relocation : sysmem_image.compressed_relocations()) {
    ++sysmem_types[relocation.type];
  }
  for (const auto& relocation : loadcore_image.compressed_relocations()) {
    ++loadcore_types[relocation.type];
  }
  check(sysmem_types == std::array<std::size_t, 8U>{
                              0U, 0U, 713U, 0U, 443U, 569U, 504U, 723U} &&
            loadcore_types == std::array<std::size_t, 8U>{
                                  0U, 0U, 123U, 0U, 270U, 313U, 261U, 374U},
        "reboot REL2 canonical type partition changed");

  const auto sysmem = sysmem_image.load(0x88000000U);
  const auto loadcore = loadcore_image.load(0x88020000U);
  std::vector<std::uint8_t> sysmem_bytes = sysmem.segments[0].bytes;
  sysmem_bytes.insert(sysmem_bytes.end(), sysmem.segments[1].bytes.begin(),
                      sysmem.segments[1].bytes.end());
  std::vector<std::uint8_t> loadcore_bytes = loadcore.segments[0].bytes;
  loadcore_bytes.insert(loadcore_bytes.end(), loadcore.segments[1].bytes.begin(),
                        loadcore.segments[1].bytes.end());
  check(sha256(sysmem_bytes) ==
            "135a2fc7c745ab6d04b056a75daa156f766d4d67819de06642d56493c2dd8e58" &&
            sha256(loadcore_bytes) ==
            "6dc5211aaa0f0b2d20759223c1965405273f840cd9a62529c36546420f6b8fdf",
        "reboot REL2 relocated bytes differ from independent oracle");
  check(sysmem.entry == 0x88010a90U && loadcore.entry == 0x88020af8U &&
            sysmem.segments[0].bytes.size() == 0x13b0cU &&
            sysmem.segments[1].bytes.size() == 0x0ac4U &&
            loadcore.segments[0].bytes.size() == 0x8098U &&
            loadcore.segments[1].bytes.size() == 0x22acU,
        "reboot module segment layout changed");
  check(get_runtime32(loadcore, 0x88020b60U) == 0x8e490030U &&
            get_runtime32(loadcore, 0x88020b6cU) == 0x312801ffU &&
            get_runtime32(loadcore, 0x88020b70U) == 0x25072000U &&
            get_runtime32(loadcore, 0x88022a30U) == 0x40074800U &&
            get_runtime32(loadcore, 0x88022a5cU) == 0x40024800U &&
            get_runtime32(loadcore, 0x88022a84U) == 0x062000aaU,
        "LoadCore syscall seed or Count-read instruction sequence changed");
  check(sysmem.module_info.has_value() &&
            sysmem.module_info->runtime_address == 0x88011f4cU &&
            sysmem.module_info->name == "sceSystemMemoryManager" &&
            sysmem.module_info->attributes == 0x1007U &&
            sysmem.exports.size() == 10U && sysmem.imports.empty(),
        "SysMem module-info inventory changed");
  check(loadcore.module_info.has_value() &&
            loadcore.module_info->runtime_address == 0x88027980U &&
            loadcore.module_info->name == "sceLoaderCore" &&
            loadcore.module_info->attributes == 0x3007U &&
            loadcore.exports.size() == 2U && loadcore.imports.size() == 6U,
        "LoadCore module-info inventory changed");
  check(sysmem.exports[1].name ==
            std::optional<std::string>("SysMemForKernel") &&
            sysmem.exports[1].function_nids.size() == 105U &&
            loadcore.exports[1].name ==
            std::optional<std::string>("LoadCoreForKernel") &&
            loadcore.exports[1].function_nids.size() == 34U &&
            loadcore.imports[0].name == "SysMemForKernel" &&
            loadcore.imports[0].function_nids.size() == 16U,
        "reboot foundation library inventory changed");
  std::size_t foundation_export_functions = 0U;
  std::size_t foundation_export_variables = 0U;
  std::size_t foundation_import_functions = 0U;
  for (const auto* module : {&sysmem, &loadcore}) {
    for (const auto& library : module->exports) {
      foundation_export_functions += library.function_nids.size();
      foundation_export_variables += library.variable_nids.size();
    }
    for (const auto& library : module->imports) {
      foundation_import_functions += library.function_nids.size();
    }
  }
  check(foundation_export_functions == 378U &&
            foundation_export_variables == 4U &&
            foundation_import_functions == 52U,
        "reboot foundation aggregate inventory changed");

  const auto sysmem_path = root / "kd/sysmem.prx";
  for (const auto& program :
       {sysmem_path, root / "kd/loadcore.prx"}) {
    expect_format_error(
        [&] {
          static_cast<void>(
              PrxImage::from_file(program.string(),
                                  RelocationDialect::loadcore)
                  .load(0x88000000U));
        },
        "reboot module decoded with ordinary REL2 numbering");
  }
  {
    auto bytes = read_binary_file(sysmem_path);
    bytes[0x13ca0U] = 1U;
    expect_format_error(
        [&] {
          static_cast<void>(
              PrxImage::parse(bytes, RelocationDialect::reboot));
        },
        "reboot REL2 reserved header mutation");
  }
  {
    auto bytes = read_binary_file(sysmem_path);
    bytes[0x13ca5U] = 6U;
    expect_format_error(
        [&] {
          static_cast<void>(
              PrxImage::parse(bytes, RelocationDialect::reboot));
        },
        "reboot REL2 invalid base offset mode");
  }
  {
    auto bytes = read_binary_file(sysmem_path);
    bytes[0x13cadU] = 8U;
    expect_format_error(
        [&] {
          static_cast<void>(
              PrxImage::parse(bytes, RelocationDialect::reboot));
        },
        "reboot REL2 raw type outside remap");
  }
  {
    auto bytes = read_binary_file(sysmem_path);
    bytes[0x13cb2U] ^= 8U;
    expect_format_error(
        [&] {
          static_cast<void>(
              PrxImage::parse(bytes, RelocationDialect::reboot));
        },
        "reboot REL2 base redirected to undersized segment");
  }
  {
    auto bytes = read_binary_file(sysmem_path);
    put32(bytes, 0x84U, 0x1af3U);
    expect_format_error(
        [&] {
          static_cast<void>(
              PrxImage::parse(bytes, RelocationDialect::reboot));
        },
        "reboot REL2 command boundary truncation");
  }
}

void test_real_firmware_function_link() {
  constexpr std::uint32_t kImporterBase = 0x88000000U;
  constexpr std::uint32_t kExporterBase = 0x88200000U;
  const std::filesystem::path root(PSP_FIRMWARE_FLASH0);
  auto importer = PrxImage::from_file(
                      (root / "kd/threadman.prx").string(),
                      RelocationDialect::loadcore)
                      .load(kImporterBase);
  const auto exporter = PrxImage::from_file(
                            (root / "kd/interruptman.prx").string(),
                            RelocationDialect::loadcore)
                            .load(kExporterBase);
  const auto imports = std::find_if(
      importer.imports.begin(), importer.imports.end(), [](const auto& library) {
        return library.name == "InterruptManagerForKernel";
      });
  const auto exports = std::find_if(
      exporter.exports.begin(), exporter.exports.end(), [](const auto& library) {
        return library.name ==
               std::optional<std::string>("InterruptManagerForKernel");
      });
  check(imports != importer.imports.end() && exports != exporter.exports.end(),
        "real direct-link golden libraries are absent");
  check(imports->version == 0x0011U && imports->attributes == 0x0009U &&
            exports->version == 0x0011U && exports->attributes == 0x0009U &&
            imports->function_nids.size() == 16U &&
            imports->function_nids.front() == 0x02314986U &&
            imports->function_stubs == 0x880186a4U &&
            exports->function_addresses.front() == 0x88202c04U,
        "real direct-link golden metadata changed");
  const auto import_index =
      static_cast<std::size_t>(std::distance(importer.imports.begin(), imports));
  const auto report = link_function_imports(
      importer, import_index, LibraryPrivilege::kernel,
      {{&*exports, LibraryPrivilege::kernel, {}}});
  check(report.status == FunctionLinkStatus::linked &&
            report.direct_stubs == 16U && report.syscall_stubs == 0U &&
            report.unresolved_stubs == 0U &&
            report.pending_variable_stubs == 1U,
        "real direct-link report changed");
  check(get_runtime32(importer, 0x880186a4U) == 0x0a080b01U,
        "first real direct-link J opcode changed from independent oracle");
  for (std::size_t i = 0; i < imports->function_nids.size(); ++i) {
    const auto found = std::find(exports->function_nids.begin(),
                                 exports->function_nids.end(),
                                 imports->function_nids[i]);
    check(found != exports->function_nids.end(),
          "real direct-link NID stopped being unique to golden provider");
    const auto position = static_cast<std::size_t>(
        std::distance(exports->function_nids.begin(), found));
    const auto stub = imports->function_stubs + static_cast<std::uint32_t>(i * 8U);
    check(get_runtime32(importer, stub) ==
              encode_direct_jump(exports->function_addresses[position]) &&
              get_runtime32(importer, stub + 4U) == 0U,
          "real direct-link stub mutation diverged from LoadCore");
  }

  const ResidentLibrary resident{&*exports, LibraryPrivilege::kernel,
                                 nullptr, nullptr};
  const auto variable_link = prepare_variable_relocations(
      importer, import_index, resident, LibraryPrivilege::kernel,
      VariableRelocationMode::link);
  check(variable_link.status() == VariableRelocationStatus::applied &&
            variable_link.report().variable_stubs == 1U &&
            variable_link.report().target_writes == 3U,
        "real variable-link preparation report changed");
  static_cast<void>(
      apply_prepared_variable_relocations(importer, variable_link));
  check(get_runtime32(importer, 0x880129fcU) == 0x3c108820U &&
            get_runtime32(importer, 0x88012b04U) == 0x3c108820U &&
            get_runtime32(importer, 0x88012a00U) == 0x8e0358b4U,
        "real grouped-HI variable link diverged from locked 6.61 oracle");
  const auto variable_unlink = prepare_variable_relocations(
      importer, import_index, resident, LibraryPrivilege::kernel,
      VariableRelocationMode::unlink);
  static_cast<void>(
      apply_prepared_variable_relocations(importer, variable_unlink));
  check(get_runtime32(importer, 0x880129fcU) == 0x3c100000U &&
            get_runtime32(importer, 0x88012b04U) == 0x3c100000U &&
            get_runtime32(importer, 0x88012a00U) == 0x8e030000U,
        "real grouped-HI variable unlink failed to restore originals");
}

void test_firmware_rel2_corpus() {
  const std::filesystem::path root(PSP_FIRMWARE_FLASH0);
  check(std::filesystem::is_directory(root),
        "configured firmware Flash0 directory is absent");
  std::vector<std::filesystem::path> programs;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
    if (entry.is_regular_file() && entry.path().extension() == ".prx") {
      programs.push_back(entry.path());
    }
  }
  std::sort(programs.begin(), programs.end());
  check(programs.size() == 288U,
        "locked 6.61 Flash0 PRX count changed from 288");

  std::size_t ordinary = 0U;
  std::size_t reboot = 0U;
  std::size_t no_entry = 0U;
  std::size_t relocation_count = 0U;
  std::size_t loaded_bytes = 0U;
  std::size_t export_libraries = 0U;
  std::size_t export_functions = 0U;
  std::size_t export_variables = 0U;
  std::size_t anonymous_exports = 0U;
  std::size_t import_libraries = 0U;
  std::size_t import_functions = 0U;
  std::size_t import_variables = 0U;
  std::size_t kernel_modules = 0U;
  std::size_t user_modules = 0U;
  std::vector<LoadedPrx> loaded_modules;
  std::vector<std::uint8_t> aggregate;
  for (const auto& program : programs) {
    const auto relative = std::filesystem::relative(program, root).generic_string();
    if (relative == "kd/loadcore.prx" || relative == "kd/sysmem.prx") {
      ++reboot;
      continue;
    }
    const auto image = PrxImage::from_file(
        program.string(), RelocationDialect::loadcore);
    check(image.sections().empty(),
          "ordinary 6.61 firmware PRX unexpectedly has sections: " + relative);
    check(!image.compressed_relocations().empty(),
          "ordinary 6.61 firmware PRX lacks REL2 records: " + relative);
    auto loaded = image.load(0x88000000U);
    check(!loaded.segments.empty(),
          "ordinary 6.61 firmware PRX did not load: " + relative);
    check(loaded.module_info.has_value(),
          "ordinary 6.61 firmware PRX lacks module info: " + relative);
    const bool kernel =
        (loaded.module_info->attributes & 0x1e00U) == 0x1000U;
    kernel_modules += kernel ? 1U : 0U;
    user_modules += kernel ? 0U : 1U;
    export_libraries += loaded.exports.size();
    import_libraries += loaded.imports.size();
    for (const auto& library : loaded.exports) {
      export_functions += library.function_nids.size();
      export_variables += library.variable_nids.size();
      anonymous_exports += !library.name.has_value();
    }
    for (const auto& library : loaded.imports) {
      import_functions += library.function_nids.size();
      import_variables += library.variable_nids.size();
    }
    aggregate.insert(aggregate.end(), relative.begin(), relative.end());
    aggregate.push_back(0U);
    relocation_count += image.compressed_relocations().size();
    if (image.entry() == 0xffffffffU) {
      check(loaded.entry == 0xffffffffU,
            "firmware no-entry sentinel was relocated: " + relative);
      ++no_entry;
    }
    for (const auto& segment : loaded.segments) {
      loaded_bytes += segment.bytes.size();
      aggregate.insert(aggregate.end(), segment.bytes.begin(),
                       segment.bytes.end());
    }
    loaded_modules.push_back(std::move(loaded));
    ++ordinary;
  }
  check(ordinary == 286U && reboot == 2U && no_entry == 44U,
        "firmware REL2 dialect partition changed");
  check(relocation_count == 1036610U && loaded_bytes == 62571672U,
        "firmware REL2 or loaded-byte aggregate count changed");
  check(export_libraries == 741U && export_functions == 14694U &&
            export_variables == 862U && anonymous_exports == 286U,
        "firmware export inventory aggregate changed");
  check(import_libraries == 2862U && import_functions == 26538U &&
            import_variables == 526U,
        "firmware import inventory aggregate changed");
  check(kernel_modules == 142U && user_modules == 144U,
        "firmware module privilege partition changed");
  check(sha256(aggregate) ==
            "5dd6bf4a2c15ba157d9dec92463c295daf62da79292df3e0e090f674393f35a1",
        "firmware relocated aggregate differs from the independent oracle");

  const auto graph_census = [](const std::vector<LoadedPrx>& modules) {
    std::array<std::array<std::size_t, 2U>, 5U> counts{};
    for (const auto& importing_module : modules) {
      const bool importer_kernel =
          (importing_module.module_info->attributes & 0x1e00U) == 0x1000U;
      for (const auto& imports : importing_module.imports) {
        const std::size_t weak =
            (imports.attributes & psprecomp::baremetal::kLibraryWeakImport) != 0U
                ? 1U
                : 0U;
        for (const auto nid : imports.function_nids) {
          std::size_t providers = 0U;
          std::optional<bool> syscall_kind;
          for (const auto& exporting_module : modules) {
            const bool exporter_kernel =
                (exporting_module.module_info->attributes & 0x1e00U) ==
                0x1000U;
            for (const auto& exports : exporting_module.exports) {
              if (!exports.name.has_value() || *exports.name != imports.name ||
                  exports.version < imports.version ||
                  (exports.attributes &
                   psprecomp::baremetal::kLibraryNoLinkExport) != 0U) {
                continue;
              }
              const bool syscall =
                  (exports.attributes &
                   psprecomp::baremetal::kLibrarySyscallExport) != 0U;
              const bool privilege_match =
                  exporter_kernel
                      ? (importer_kernel ? !syscall : syscall)
                      : !importer_kernel;
              if (!privilege_match ||
                  std::find(exports.function_nids.begin(),
                            exports.function_nids.end(), nid) ==
                      exports.function_nids.end()) {
                continue;
              }
              check(!syscall_kind.has_value() || *syscall_kind == syscall,
                    "eligible providers disagree on direct/syscall technique");
              syscall_kind = syscall;
              ++providers;
            }
          }
          if (providers == 0U) {
            ++counts[4U][weak];
          } else if (providers == 1U) {
            ++counts[syscall_kind.value() ? 1U : 0U][weak];
          } else {
            ++counts[syscall_kind.value() ? 3U : 2U][weak];
          }
        }
      }
    }
    return counts;
  };
  const auto ordinary_graph = graph_census(loaded_modules);
  check(ordinary_graph[0U] == std::array<std::size_t, 2U>{6044U, 7385U} &&
            ordinary_graph[1U] == std::array<std::size_t, 2U>{3344U, 249U} &&
            ordinary_graph[2U] == std::array<std::size_t, 2U>{7322U, 201U} &&
            ordinary_graph[3U] == std::array<std::size_t, 2U>{313U, 53U} &&
            ordinary_graph[4U] == std::array<std::size_t, 2U>{1423U, 204U},
        "firmware function-link graph partition changed");

  loaded_modules.push_back(
      PrxImage::from_file((root / "kd/sysmem.prx").string(),
                          RelocationDialect::reboot)
          .load(0x88000000U));
  loaded_modules.push_back(
      PrxImage::from_file((root / "kd/loadcore.prx").string(),
                          RelocationDialect::reboot)
          .load(0x88020000U));
  const auto complete_graph = graph_census(loaded_modules);
  check(complete_graph[0U] == std::array<std::size_t, 2U>{7244U, 7573U} &&
            complete_graph[1U] == std::array<std::size_t, 2U>{3586U, 249U} &&
            complete_graph[2U] == std::array<std::size_t, 2U>{7322U, 224U} &&
            complete_graph[3U] == std::array<std::size_t, 2U>{313U, 53U} &&
            complete_graph[4U] == std::array<std::size_t, 2U>{0U, 26U},
        "complete firmware function-link graph partition changed");
}
#endif

void test_guest_syscall_table() {
  constexpr std::uint32_t kSeed = 0x2042U;
  constexpr std::uint32_t kUndefined = 0x88001000U;
  constexpr std::uint32_t kPoison = 0x88002000U;
  constexpr LoadCoreBootSeedInputs kBootInputs{0x12345000U, 0x242U};
  constexpr LoadCoreBootSeedInputs kWrappedBootInputs{0xffffffffU, 1U};
  static_assert(loadcore_boot_random(kBootInputs) == 0x12345242U);
  static_assert(loadcore_syscall_seed(kBootInputs) == kSeed);
  static_assert(loadcore_boot_random(kWrappedBootInputs) == 0U);
  static_assert(loadcore_syscall_seed(kWrappedBootInputs) == 0x2000U);
  GuestSyscallTable boot_table(kBootInputs, kUndefined, kPoison);
  check(boot_table.logical_seed() == kSeed,
        "boot-derived syscall-table seed changed");

  {
    GuestSyscallTable live_table(kBootInputs, kUndefined, kPoison);
    ScriptedCountSource live_count({2U, 5U});
    const auto allocation = live_table.allocate(
        {0x88010000U, 0x88020000U, 0x88030000U}, live_count);
    check(allocation.has_value() && live_count.reads() == 2U &&
              !live_count.overread() && allocation->extra_entries() == 3U &&
              allocation->rotation() == 2U,
          "live Count allocation did not consume and apply two samples");
  }
  {
    GuestSyscallTable live_table(kBootInputs, kUndefined, kPoison);
    ScriptedCountSource live_count({3U, 0xffffffffU});
    const auto padding_only = live_table.allocate({}, live_count);
    check(padding_only.has_value() && live_count.reads() == 2U &&
              !live_count.overread() &&
              padding_only->reserved_entries() == 4U &&
              padding_only->rotation() == 0U,
          "zero-function allocation did not consume both Count reads");
  }
  {
    GuestSyscallTable live_table(kBootInputs, kUndefined, kPoison);
    std::vector<std::uint32_t> full_targets(4092U, 0x88040000U);
    ScriptedCountSource live_count({3U, 4091U, 0U, 0xabcdef01U});
    const auto full = live_table.allocate(full_targets, live_count);
    check(full.has_value() && live_count.reads() == 2U,
          "live Count full-table fixture failed");
    const auto preserved_target = live_table.target(kSeed);
    const auto no_fit = live_table.allocate({}, live_count);
    check(!no_fit.has_value() && live_count.reads() == 4U &&
              !live_count.overread() &&
              live_table.target(kSeed) == preserved_target &&
              live_table.owns(*full),
          "no-fit allocation skipped Count #2 or mutated the live table");
  }
  {
    GuestSyscallTable live_table(kBootInputs, kUndefined, kPoison);
    std::vector<std::uint32_t> oversized(4096U, 0x88050000U);
    ScriptedCountSource live_count({0U, 7U});
    check(!live_table.allocate(oversized, live_count).has_value() &&
              live_count.reads() == 2U && !live_count.overread(),
          "capacity no-fit did not consume exactly two live Count reads");
    check(!live_table.allocate(oversized, 0U, 7U).has_value(),
          "explicit capacity no-fit did not return allocation failure");
    const auto after_no_fit =
        live_table.allocate({0x88060000U}, 0U, 0U);
    check(after_no_fit.has_value() &&
              after_no_fit->relative_start() == 0U,
          "capacity no-fit mutated allocator metadata");
  }
  {
    GuestSyscallTable live_table(kBootInputs, kUndefined, kPoison);
    CatchingReentrantCountSource reentrant_count;
    reentrant_count.set_operation([&] {
      static_cast<void>(live_table.allocate({0x88070000U}, 0U, 0U));
    });
    const auto allocation =
        live_table.allocate({0x88080000U}, reentrant_count);
    check(allocation.has_value() && reentrant_count.reads() == 2U &&
              reentrant_count.rejected() &&
              !reentrant_count.unexpected_failure() &&
              allocation->relative_start() == 0U,
          "live Count source reentered and corrupted the syscall allocator");
  }

  GuestSyscallTable table(kSeed, kUndefined, kPoison);
  check(table.logical_seed() == kSeed && table.byte_seed() == kSeed * 4U &&
            table.target(kSeed) == kUndefined &&
            table.target(kSeed + 4095U) == kUndefined,
        "guest syscall table initialization changed");

  const auto first_result = table.allocate(
      {0x88010000U, 0x88020000U, 0x08030000U}, 2U, 5U);
  check(first_result.has_value(), "first syscall reservation failed");
  const auto first = *first_result;
  check(first.relative_start() == 0U && first.extra_entries() == 3U &&
            first.reserved_entries() == 6U && first.rotation() == 2U &&
            first.function_indices() ==
                std::vector<std::uint32_t>{kSeed + 2U, kSeed + 3U,
                                           kSeed + 4U},
        "Count-derived syscall reservation layout changed");
  check(table.target(kSeed + 2U) == 0x08010000U &&
            table.target(kSeed + 3U) == 0x08020000U &&
            table.target(kSeed + 4U) == 0x08030000U &&
            table.target(kSeed) == kPoison &&
            table.target(kSeed + 1U) == kPoison &&
            table.target(kSeed + 5U) == kPoison,
        "syscall function masking or poison permutation changed");

  constexpr std::uint32_t kImporterBase = 0x08800000U;
  LoadedPrx importer;
  importer.segments.push_back(
      LoadedSegment{kImporterBase, std::vector<std::uint8_t>(0x20U, 0xaaU),
                    0U, 0U, 0U, std::nullopt});
  psprecomp::baremetal::ImportLibrary imports;
  imports.name = "RotatedSyscalls";
  imports.function_nids = {0x22222222U, 0x99999999U};
  imports.function_stubs = kImporterBase;
  importer.imports.push_back(imports);
  psprecomp::baremetal::ExportLibrary exports;
  exports.name = "RotatedSyscalls";
  exports.attributes = psprecomp::baremetal::kLibrarySyscallExport;
  exports.function_nids = {0x11111111U, 0x22222222U, 0x33333333U};
  exports.function_addresses = {0x88010000U, 0x88020000U, 0x08030000U};
  const auto link_report = link_function_imports(
      importer, 0U, LibraryPrivilege::user,
      {{&exports, LibraryPrivilege::kernel, &table, &first}});
  check(link_report.status == FunctionLinkStatus::linked &&
            link_report.syscall_stubs == 1U &&
            link_report.unresolved_stubs == 1U &&
            get_runtime32(importer, kImporterBase) == 0x03e00008U &&
            get_runtime32(importer, kImporterBase + 4U) ==
                encode_syscall(kSeed + 3U) &&
            get_runtime32(importer, kImporterBase + 8U) == 0x0000054cU &&
            get_runtime32(importer, kImporterBase + 12U) == 0U &&
            table.target(kSeed + 2U) == 0x08010000U &&
            table.target(kSeed + 3U) == 0x88020000U &&
            table.target(kSeed + 4U) == 0x08030000U &&
            table.target(kSeed) == kPoison,
        "rotated syscall link unmasked or patched the wrong guest entry");

  const auto second_result = table.allocate({0x88040000U}, 0U, 99U);
  check(second_result.has_value() && second_result->relative_start() == 6U &&
            second_result->reserved_entries() == 2U &&
            second_result->rotation() == 0U,
        "syscall allocator is not first-fit");
  const auto second = *second_result;
  const auto stale_first = first;
  const auto stale_target = table.target(kSeed + 2U);
  check(table.release(first) && table.target(kSeed + 2U) == stale_target,
        "syscall release cleared table contents instead of allocator metadata");

  const auto reused_result = table.allocate({0x88050000U}, 0U, 0U);
  check(reused_result.has_value() && reused_result->relative_start() == 0U,
        "released syscall range was not reused by first fit");
  const auto reused = *reused_result;
  check(!table.release(stale_first) && table.owns(reused),
        "stale syscall handle released a newer reservation at the same start");

  GuestSyscallTable other(kSeed, kUndefined, kPoison);
  check(!other.owns(reused),
        "syscall allocation was accepted by a different guest table");
  expect_format_error(
      [&] { other.unmask_function(reused, 0U); },
      "cross-table syscall allocation");
  check(table.release(reused) && table.release(second),
        "adjacent syscall ranges did not release");

  std::vector<std::uint32_t> full_targets(4092U, 0x88060000U);
  const auto full_result = table.allocate(full_targets, 3U, 4091U);
  check(full_result.has_value() && full_result->relative_start() == 0U &&
            full_result->reserved_entries() == 4096U &&
            !table.allocate({}, 0U, 0U).has_value(),
        "coalesced syscall table did not support exact-fit/exhaustion");
  check(table.release(*full_result), "exact-fit syscall release failed");

  const auto padding_only = table.allocate({}, 3U, 0xffffffffU);
  check(padding_only.has_value() && padding_only->reserved_entries() == 4U &&
            padding_only->extra_entries() == 4U &&
            padding_only->rotation() == 0U &&
            padding_only->function_indices().empty(),
        "zero-function syscall reservation changed");
  check(table.release(*padding_only),
        "zero-function syscall reservation did not release");

  expect_format_error(
      [&] {
        GuestSyscallTable invalid_seed(0x000ff001U, kUndefined, kPoison);
        static_cast<void>(invalid_seed);
      },
      "syscall seed outside 20-bit code space");
  expect_format_error([&] { static_cast<void>(table.target(kSeed - 1U)); },
                      "syscall index below seed");
  expect_format_error(
      [&] { static_cast<void>(table.target(kSeed + 4096U)); },
      "syscall index beyond table");
}

void test_live_count_registry() {
  constexpr LoadCoreBootSeedInputs kBootInputs{0x12345000U, 0x242U};
  constexpr std::uint32_t kUndefined = 0x88001000U;
  constexpr std::uint32_t kPoison = 0x88002000U;
  auto count_source =
      std::make_shared<ScriptedCountSource>(std::vector<std::uint32_t>{2U, 5U});
  GuestSyscallTable table(kBootInputs, kUndefined, kPoison);
  ResidentRegistry registry(&table, {}, count_source);

  psprecomp::baremetal::ExportLibrary direct;
  direct.name = "LiveCountDirect";
  direct.version = 0x0100U;
  direct.function_nids = {0x10101010U};
  direct.function_addresses = {0x88010100U};
  const auto direct_result =
      registry.register_library(direct, LibraryPrivilege::kernel);
  check(direct_result.status == ResidentRegistrationStatus::registered &&
            count_source->reads() == 0U,
        "direct registration consumed the live Count source");

  psprecomp::baremetal::ExportLibrary syscall = direct;
  syscall.name = "LiveCountSyscall";
  syscall.attributes = psprecomp::baremetal::kLibrarySyscallExport;
  const auto illegal =
      registry.register_library(syscall, LibraryPrivilege::user);
  check(illegal.status == ResidentRegistrationStatus::illegal_permission &&
            count_source->reads() == 0U,
        "illegal user syscall registration consumed Count");

  ResidentRegistry missing_table(nullptr, {}, count_source);
  expect_format_error(
      [&] {
        static_cast<void>(missing_table.register_library(
            syscall, LibraryPrivilege::kernel));
      },
      "live Count registry without syscall table");
  GuestSyscallTable source_less_table(kBootInputs, kUndefined, kPoison);
  ResidentRegistry missing_source(&source_less_table);
  expect_format_error(
      [&] {
        static_cast<void>(missing_source.register_library(
            syscall, LibraryPrivilege::kernel));
      },
      "syscall registry without Count source or samples");
  check(count_source->reads() == 0U,
        "missing runtime prerequisites consumed Count");

  auto weak_v2 = syscall;
  weak_v2.name = "LiveCountWeakVersion";
  weak_v2.version = 0x0200U;
  weak_v2.attributes = static_cast<std::uint16_t>(
      psprecomp::baremetal::kLibrarySyscallExport |
      psprecomp::baremetal::kLibraryWeakExport);
  const auto weak_result = registry.register_library(
      weak_v2, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
  auto weak_v1 = weak_v2;
  weak_v1.version = 0x0100U;
  const auto not_needed =
      registry.register_library(weak_v1, LibraryPrivilege::kernel);
  check(weak_result.status == ResidentRegistrationStatus::registered &&
            not_needed.status == ResidentRegistrationStatus::not_needed &&
            count_source->reads() == 0U,
        "explicit or not-needed registration consumed live Count");

  const auto live =
      registry.register_library(syscall, LibraryPrivilege::kernel);
  check(live.status == ResidentRegistrationStatus::registered &&
            live.registration.has_value() && count_source->reads() == 2U,
        "accepted live-source registration did not consume two reads");
  const auto duplicate =
      registry.register_library(syscall, LibraryPrivilege::kernel);
  check(duplicate.status == ResidentRegistrationStatus::already_exists &&
            count_source->reads() == 2U,
        "duplicate registration consumed live Count");

  auto explicit_syscall = syscall;
  explicit_syscall.name = "ExplicitCountOverride";
  const auto explicit_result = registry.register_library(
      explicit_syscall, LibraryPrivilege::kernel,
      SyscallCountSamples{3U, 7U});
  check(explicit_result.status == ResidentRegistrationStatus::registered &&
            count_source->reads() == 2U && !count_source->overread(),
        "explicit Count samples did not override the live source");

  GuestSyscallTable full_table(kBootInputs, kUndefined, kPoison);
  std::vector<std::uint32_t> full_targets(4092U, 0x88050000U);
  const auto full = full_table.allocate(full_targets, 3U, 0U);
  check(full.has_value(), "live registry full-table fixture failed");
  auto full_source = std::make_shared<ScriptedCountSource>(
      std::vector<std::uint32_t>{2U, 5U, 0U, 7U});
  ResidentRegistry full_registry(&full_table, {}, full_source);
  auto full_syscall = syscall;
  full_syscall.name = "LiveCountFull";
  const auto exhausted =
      full_registry.register_library(full_syscall, LibraryPrivilege::kernel);
  check(exhausted.status == ResidentRegistrationStatus::syscall_table_full &&
            full_source->reads() == 2U && full_table.owns(*full),
        "full registry did not consume two Count reads without mutation");
  check(full_table.release(*full),
        "live registry full-table fixture did not release");
  const auto retry =
      full_registry.register_library(full_syscall, LibraryPrivilege::kernel);
  check(retry.status == ResidentRegistrationStatus::registered &&
            retry.registration.has_value() && full_source->reads() == 4U &&
            !full_source->overread(),
        "live registry retry did not consume the next two Count reads");
  const auto full_duplicate =
      full_registry.register_library(full_syscall, LibraryPrivilege::kernel);
  check(full_duplicate.status == ResidentRegistrationStatus::already_exists &&
            full_source->reads() == 4U && !full_source->overread(),
        "post-success duplicate consumed live Count");

  GuestSyscallTable reentrant_table(kBootInputs, kUndefined, kPoison);
  auto reentrant_source = std::make_shared<CatchingReentrantCountSource>();
  ResidentRegistry reentrant_registry(&reentrant_table, {},
                                      reentrant_source);
  auto reentrant_syscall = syscall;
  reentrant_syscall.name = "ReentrantCountSource";
  reentrant_source->set_operation([&] {
    static_cast<void>(reentrant_registry.register_library(
        direct, LibraryPrivilege::kernel));
  });
  const auto reentrant_result = reentrant_registry.register_library(
      reentrant_syscall, LibraryPrivilege::kernel);
  check(reentrant_result.status == ResidentRegistrationStatus::registered &&
            reentrant_source->reads() == 2U &&
            reentrant_source->rejected() &&
            !reentrant_source->unexpected_failure() &&
            reentrant_registry.size() == 1U,
        "live Count source reentered and corrupted registry admission");
}

void test_resident_registry() {
  check(resident_library_hash("LoadCoreForKernel") == 66U &&
            resident_library_hash("GoldenLibrary") == 30U &&
            resident_library_hash("Collision10") == 88U &&
            resident_library_hash("Collision50") == 88U &&
            resident_library_hash(std::string("\x80", 1U)) == 95U,
        "LoadCore resident-library hash changed");

  GuestSyscallTable syscall_table(0x2042U, 0x88001000U, 0x88002000U);
  ResidentRegistry registry(&syscall_table);

  psprecomp::baremetal::ExportLibrary collision_v1;
  collision_v1.name = "Collision10";
  collision_v1.version = 0x0101U;
  collision_v1.attributes = psprecomp::baremetal::kLibraryWeakExport;
  collision_v1.function_nids = {0x10101010U};
  collision_v1.function_addresses = {0x88010100U};
  const auto v1_result = registry.register_library(
      collision_v1, LibraryPrivilege::kernel);
  check(v1_result.status == ResidentRegistrationStatus::registered &&
            v1_result.registration.has_value(),
        "initial weak resident registration failed");
  const auto v1 = *v1_result.registration;

  auto collision_other = collision_v1;
  collision_other.name = "Collision50";
  collision_other.version = 0x0700U;
  collision_other.attributes = 0U;
  collision_other.function_addresses = {0x88050500U};
  const auto other_result = registry.register_library(
      collision_other, LibraryPrivilege::kernel);
  check(other_result.status == ResidentRegistrationStatus::registered &&
            other_result.registration.has_value(),
        "hash-collision resident registration failed");
  const auto other = *other_result.registration;
  collision_other.name = "MutatedAfterRegistration";
  collision_other.version = 0xffffU;
  collision_other.attributes = psprecomp::baremetal::kLibrarySyscallExport;
  collision_other.function_nids[0] = 0xdeadbeefU;
  collision_other.function_addresses[0] = 0x880bad00U;

  auto collision_v2 = collision_v1;
  collision_v2.version = 0x0102U;
  collision_v2.function_addresses = {0x88020200U};
  const auto v2_result = registry.register_library(
      collision_v2, LibraryPrivilege::kernel);
  check(v2_result.status == ResidentRegistrationStatus::registered &&
            v2_result.registration.has_value() && registry.size() == 3U,
        "newer weak resident version was not registered at bucket head");
  const auto v2 = *v2_result.registration;

  const auto make_importer = [](const std::string& name,
                                std::uint32_t runtime_address) {
    LoadedPrx image;
    image.segments.push_back(
        LoadedSegment{runtime_address, std::vector<std::uint8_t>(8U, 0xaaU),
                      0U, 0U, 0U, std::nullopt});
    psprecomp::baremetal::ImportLibrary imports;
    imports.name = name;
    imports.version = 0x0100U;
    imports.function_nids = {0x10101010U};
    imports.function_stubs = runtime_address;
    image.imports.push_back(imports);
    return image;
  };

  auto importer = make_importer("Collision10", 0x88080000U);
  auto report = registry.link_imports(importer, 0U, LibraryPrivilege::kernel);
  check(report.status == FunctionLinkStatus::linked &&
            report.resident_index == std::optional<std::size_t>(0U) &&
            get_runtime32(importer, 0x88080000U) ==
                encode_direct_jump(0x88020200U),
        "registry did not link the newest bucket-head resident");

  check(registry.unregister(v2) && !registry.unregister(v2) &&
            !registry.owns(v2),
        "resident unregister did not reject a stale generation");
  importer = make_importer("Collision10", 0x88080000U);
  report = registry.link_imports(importer, 0U, LibraryPrivilege::kernel);
  check(report.status == FunctionLinkStatus::linked &&
            report.resident_index == std::optional<std::size_t>(1U) &&
            get_runtime32(importer, 0x88080000U) ==
                encode_direct_jump(0x88010100U),
        "registry did not preserve collision order after head removal");

  importer = make_importer("Collision50", 0x88080000U);
  report = registry.link_imports(importer, 0U, LibraryPrivilege::kernel);
  check(report.status == FunctionLinkStatus::linked &&
            report.resident_index == std::optional<std::size_t>(0U) &&
            get_runtime32(importer, 0x88080000U) ==
                encode_direct_jump(0x88050500U),
        "registry retained a caller-owned export pointer instead of a stable copy");

  const auto not_needed = registry.register_library(
      collision_v1, LibraryPrivilege::kernel);
  check(not_needed.status == ResidentRegistrationStatus::not_needed &&
            !not_needed.registration.has_value() && registry.size() == 2U,
        "same/older weak resident version consumed registry state");

  auto collision_v3 = collision_v1;
  collision_v3.version = 0x0103U;
  collision_v3.attributes = 0U;
  collision_v3.function_addresses = {0x88030300U};
  const auto v3_result = registry.register_library(
      collision_v3, LibraryPrivilege::kernel);
  check(v3_result.status == ResidentRegistrationStatus::registered &&
            v3_result.registration.has_value(),
        "new non-weak resident did not replace weak versions");
  auto collision_v4 = collision_v1;
  collision_v4.version = 0x0104U;
  const auto denied = registry.register_library(
      collision_v4, LibraryPrivilege::kernel);
  check(denied.status == ResidentRegistrationStatus::already_exists &&
            !denied.registration.has_value(),
        "non-weak resident allowed a later duplicate registration");

  auto privilege_library = collision_v1;
  privilege_library.name = "PrivilegeMismatch";
  const auto privilege_kernel = registry.register_library(
      privilege_library, LibraryPrivilege::kernel);
  privilege_library.version = 0x0102U;
  const auto privilege_user = registry.register_library(
      privilege_library, LibraryPrivilege::user);
  check(privilege_kernel.status == ResidentRegistrationStatus::registered &&
            privilege_user.status ==
                ResidentRegistrationStatus::already_exists,
        "resident privilege mismatch was accepted");

  auto auto_v1 = collision_v1;
  auto_v1.name = "AutoNormalized";
  auto_v1.attributes = static_cast<std::uint16_t>(
      psprecomp::baremetal::kLibraryAutoExport |
      psprecomp::baremetal::kLibraryWeakExport);
  const auto auto_v1_result = registry.register_library(
      auto_v1, LibraryPrivilege::kernel);
  auto auto_v2 = auto_v1;
  auto_v2.version = 0x0102U;
  auto_v2.function_addresses = {0x880a0200U};
  const auto auto_v2_result = registry.register_library(
      auto_v2, LibraryPrivilege::kernel);
  check(auto_v1_result.status == ResidentRegistrationStatus::registered &&
            auto_v2_result.status == ResidentRegistrationStatus::registered,
        "AUTO normalization cleared WEAK or blocked resident registration");
  importer = make_importer("AutoNormalized", 0x88080000U);
  report = registry.link_imports(importer, 0U, LibraryPrivilege::kernel);
  check(report.status == FunctionLinkStatus::linked &&
            get_runtime32(importer, 0x88080000U) ==
                encode_direct_jump(0x880a0200U),
        "normalized AUTO resident did not participate in lookup");

  auto auto_no_link = collision_v1;
  auto_no_link.name = "AutoNoLink";
  auto_no_link.attributes = static_cast<std::uint16_t>(
      psprecomp::baremetal::kLibraryAutoExport |
      psprecomp::baremetal::kLibraryNoLinkExport);
  const auto auto_no_link_result = registry.register_library(
      auto_no_link, LibraryPrivilege::kernel);
  importer = make_importer("AutoNoLink", 0x88080000U);
  const auto before_no_link = importer.segments[0].bytes;
  report = registry.link_imports(importer, 0U, LibraryPrivilege::kernel);
  check(auto_no_link_result.status ==
            ResidentRegistrationStatus::registered &&
            report.status == FunctionLinkStatus::export_cannot_be_linked &&
            importer.segments[0].bytes == before_no_link,
        "AUTO normalization cleared NOLINK or mutated a fatal import");

  ResidentRegistry other_registry(&syscall_table);
  check(!other_registry.owns(v1) && !other_registry.unregister(v1),
        "resident handle was accepted by a different registry");

  ResidentRegistry registry_without_syscalls;
  auto precedence_direct = collision_v1;
  precedence_direct.name = "DuplicatePrecedence";
  precedence_direct.attributes = 0U;
  const auto precedence_direct_result =
      registry_without_syscalls.register_library(
          precedence_direct, LibraryPrivilege::kernel);
  auto precedence_syscall = precedence_direct;
  precedence_syscall.attributes =
      psprecomp::baremetal::kLibrarySyscallExport;
  const auto precedence_duplicate =
      registry_without_syscalls.register_library(
          precedence_syscall, LibraryPrivilege::kernel);
  check(precedence_direct_result.status ==
            ResidentRegistrationStatus::registered &&
            precedence_duplicate.status ==
                ResidentRegistrationStatus::already_exists,
        "syscall prerequisites ran before duplicate admission");

  psprecomp::baremetal::ExportLibrary syscall_export;
  syscall_export.name = "RegistrySyscall";
  syscall_export.version = 0x0100U;
  syscall_export.attributes = psprecomp::baremetal::kLibrarySyscallExport;
  syscall_export.function_nids = {0x10101010U};
  syscall_export.function_addresses = {0x88070700U};
  expect_format_error(
      [&] {
        static_cast<void>(registry.register_library(
            syscall_export, LibraryPrivilege::kernel));
      },
      "registry syscall resident without Count samples");
  const auto illegal_user = registry.register_library(
      syscall_export, LibraryPrivilege::user);
  check(illegal_user.status ==
            ResidentRegistrationStatus::illegal_permission,
        "user resident was allowed to export syscalls");
  const auto syscall_result = registry.register_library(
      syscall_export, LibraryPrivilege::kernel, SyscallCountSamples{2U, 5U});
  check(syscall_result.status == ResidentRegistrationStatus::registered &&
            syscall_result.registration.has_value(),
        "registry syscall reservation failed");
  const auto syscall_registration = *syscall_result.registration;
  importer = make_importer("RegistrySyscall", 0x08880000U);
  report = registry.link_imports(importer, 0U, LibraryPrivilege::user);
  check(report.status == FunctionLinkStatus::linked &&
            report.syscall_stubs == 1U &&
            get_runtime32(importer, 0x08880000U) == 0x03e00008U &&
            get_runtime32(importer, 0x08880004U) ==
                encode_syscall(0x2042U) &&
            syscall_table.target(0x2042U) == 0x88070700U,
        "registry did not bind and unmask its syscall allocation");

  std::vector<std::uint32_t> full_targets(4088U, 0x88090000U);
  const auto full = syscall_table.allocate(full_targets, 3U, 0U);
  check(full.has_value(), "registry exhaustion fixture failed");
  const auto duplicate_while_full = registry.register_library(
      syscall_export, LibraryPrivilege::kernel, SyscallCountSamples{2U, 5U});
  check(duplicate_while_full.status ==
            ResidentRegistrationStatus::already_exists,
        "duplicate decision did not precede syscall table exhaustion");
  auto full_export = syscall_export;
  full_export.name = "FullSyscallTable";
  const auto exhausted = registry.register_library(
      full_export, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
  check(exhausted.status ==
            ResidentRegistrationStatus::syscall_table_full,
        "registry inserted a syscall resident after allocation failure");
  check(syscall_table.release(*full),
        "registry exhaustion fixture did not release");
  const auto retry = registry.register_library(
      full_export, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
  check(retry.status == ResidentRegistrationStatus::registered &&
            retry.registration.has_value() &&
            registry.unregister(*retry.registration),
        "registry allocation retry did not succeed after space returned");

  check(registry.unregister(syscall_registration),
        "registry did not release a syscall resident");
  const auto reused = syscall_table.allocate({0x88080800U}, 0U, 0U);
  check(reused.has_value() && reused->relative_start() == 0U,
        "resident unregister did not return its syscall range");
  check(syscall_table.release(*reused),
        "reused registry syscall range did not release");

  auto no_link_syscall = syscall_export;
  no_link_syscall.name = "NoLinkSyscall";
  no_link_syscall.attributes = static_cast<std::uint16_t>(
      psprecomp::baremetal::kLibrarySyscallExport |
      psprecomp::baremetal::kLibraryNoLinkExport);
  const auto no_link_syscall_result = registry.register_library(
      no_link_syscall, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
  check(no_link_syscall_result.status ==
            ResidentRegistrationStatus::registered &&
            syscall_table.target(0x2042U) == 0x08070700U &&
            registry.unregister(*no_link_syscall_result.registration),
        "NOLINK syscall resident did not allocate and release guest state");

  expect_format_error(
      [&] {
        static_cast<void>(registry.register_library(
            collision_v1, LibraryPrivilege::kernel,
            SyscallCountSamples{0U, 0U}));
      },
      "direct resident with syscall Count samples");
  psprecomp::baremetal::ExportLibrary nameless;
  expect_format_error(
      [&] {
        static_cast<void>(registry.register_library(
            nameless, LibraryPrivilege::kernel));
      },
      "nameless resident registration");

  check(registry.unregister(*v3_result.registration) &&
            registry.unregister(*privilege_kernel.registration) &&
            registry.unregister(*auto_v2_result.registration) &&
            registry.unregister(*auto_v1_result.registration) &&
            registry.unregister(*auto_no_link_result.registration) &&
            registry.unregister(other) && registry.unregister(v1),
        "registry cleanup failed");
}

std::shared_ptr<LoadedPrx> make_durable_importer(
    const std::string& name, std::uint32_t base,
    std::uint32_t entry_identity, bool weak) {
  auto importer = std::make_shared<LoadedPrx>();
  importer->segments.push_back(
      LoadedSegment{base, std::vector<std::uint8_t>(0x100U, 0xaaU),
                    0U, 0U, 0U, std::nullopt});
  psprecomp::baremetal::ImportLibrary imports;
  imports.name = name;
  imports.version = 0x0100U;
  imports.attributes = weak ? psprecomp::baremetal::kLibraryWeakImport : 0U;
  imports.function_nids = {0x10101010U};
  imports.function_stubs = base;
  imports.runtime_address = entry_identity;
  importer->imports.push_back(imports);
  return importer;
}

psprecomp::baremetal::ExportLibrary make_durable_export(
    const std::string& name, std::uint16_t version,
    std::uint16_t attributes, std::uint32_t target) {
  psprecomp::baremetal::ExportLibrary library;
  library.name = name;
  library.version = version;
  library.attributes = attributes;
  library.function_nids = {0x10101010U};
  library.function_addresses = {target};
  return library;
}

void test_resident_client_lifecycle() {
  GuestSyscallTable syscall_table(0x2100U, 0x88001000U, 0x88002000U);
  ResidentRegistry registry(&syscall_table);

  auto late = make_durable_importer(
      "LateResident", 0x08810000U, 0x08810080U, true);
  const auto late_queued = registry.link_client(
      late, 0U, LibraryPrivilege::user);
  check(late_queued.status ==
            FunctionClientRegistrationStatus::weak_queued &&
            late_queued.registration.has_value() &&
            late_queued.report.status == FunctionLinkStatus::weak_unresolved &&
            registry.client_count() == 1U &&
            registry.queued_client_count() == 1U &&
            get_runtime32(*late, 0x08810000U) == 0x0000054cU &&
            get_runtime32(*late, 0x08810004U) == 0U,
        "weak unresolved client was not queued with NOT_LINKED stubs");
  const auto late_duplicate = registry.link_client(
      late, 0U, LibraryPrivilege::kernel);
  check(late_duplicate.status ==
            FunctionClientRegistrationStatus::already_tracked &&
            late_duplicate.registration.has_value() &&
            registry.client_count() == 1U,
        "durable client identity was registered twice");

  auto late_export = make_durable_export(
      "LateResident", 0x0001U,
      psprecomp::baremetal::kLibraryNoLinkExport, 0x08820100U);
  const auto late_resident = registry.register_library(
      late_export, LibraryPrivilege::user);
  check(late_resident.status == ResidentRegistrationStatus::registered &&
            registry.queued_client_count() == 0U &&
            get_runtime32(*late, 0x08810000U) ==
                encode_direct_jump(0x08820100U),
        "registration retry re-applied NOLINK/version selection");
  check(registry.unlink_client(*late_duplicate.registration) &&
            !registry.unlink_client(*late_queued.registration) &&
            get_runtime32(*late, 0x08810000U) == 0x03e00008U &&
            get_runtime32(*late, 0x08810004U) == 0U &&
            registry.unregister(*late_resident.registration),
        "explicit durable unlink did not write JR RA/NOP or deduplicate handles");

  auto user_waiter = make_durable_importer(
      "UserRetry", 0x08811000U, 0x08811080U, true);
  auto kernel_waiter = make_durable_importer(
      "UserRetry", 0x88012000U, 0x88012080U, true);
  const auto user_waiter_result = registry.link_client(
      user_waiter, 0U, LibraryPrivilege::user);
  const auto kernel_waiter_result = registry.link_client(
      kernel_waiter, 0U, LibraryPrivilege::kernel);
  auto user_retry_export = make_durable_export(
      "UserRetry", 0x0100U, 0U, 0x08822000U);
  const auto user_retry_resident = registry.register_library(
      user_retry_export, LibraryPrivilege::user);
  check(user_retry_resident.status == ResidentRegistrationStatus::registered &&
            registry.queued_client_count() == 1U &&
            get_runtime32(*user_waiter, 0x08811000U) ==
                encode_direct_jump(0x08822000U) &&
            get_runtime32(*kernel_waiter, 0x88012000U) == 0x0000054cU,
        "user resident consumed a queued kernel client");
  check(registry.unlink_client(*user_waiter_result.registration) &&
            registry.unlink_client(*kernel_waiter_result.registration) &&
            registry.unregister(*user_retry_resident.registration),
        "user retry fixtures did not clean up");

  {
    GuestSyscallTable bypass_table(0x2180U, 0x88001000U, 0x88002000U);
    ResidentRegistry bypass_registry(&bypass_table);
    auto user_direct_waiter = make_durable_importer(
        "RetryKernelDirect", 0x08813000U, 0x08813080U, true);
    const auto user_direct_result = bypass_registry.link_client(
        user_direct_waiter, 0U, LibraryPrivilege::user);
    auto kernel_direct = make_durable_export(
        "RetryKernelDirect", 0x0001U,
        psprecomp::baremetal::kLibraryNoLinkExport, 0x88013100U);
    const auto kernel_direct_result = bypass_registry.register_library(
        kernel_direct, LibraryPrivilege::kernel);
    check(get_runtime32(*user_direct_waiter, 0x08813000U) ==
              encode_direct_jump(0x88013100U),
          "queued user retry reapplied the kernel-direct privilege gate");

    auto kernel_syscall_waiter = make_durable_importer(
        "RetryKernelSyscall", 0x88014000U, 0x88014080U, true);
    const auto kernel_syscall_client = bypass_registry.link_client(
        kernel_syscall_waiter, 0U, LibraryPrivilege::kernel);
    auto kernel_syscall = make_durable_export(
        "RetryKernelSyscall", 0x0001U,
        psprecomp::baremetal::kLibrarySyscallExport |
            psprecomp::baremetal::kLibraryNoLinkExport,
        0x88014100U);
    const auto kernel_syscall_result = bypass_registry.register_library(
        kernel_syscall, LibraryPrivilege::kernel,
        SyscallCountSamples{0U, 0U});
    check(get_runtime32(*kernel_syscall_waiter, 0x88014000U) ==
              0x03e00008U &&
              get_runtime32(*kernel_syscall_waiter, 0x88014004U) ==
                  encode_syscall(0x2180U),
          "queued kernel retry reapplied the kernel-syscall privilege gate");
    check(bypass_registry.unlink_client(*user_direct_result.registration) &&
              bypass_registry.unlink_client(*kernel_syscall_client.registration) &&
              bypass_registry.unregister(*kernel_syscall_result.registration) &&
              bypass_registry.unregister(*kernel_direct_result.registration),
          "retry privilege-bypass fixtures did not clean up");
  }

  auto upgrade_v1 = make_durable_export(
      "UpgradeResident", 0x0100U,
      psprecomp::baremetal::kLibraryWeakExport, 0x88030100U);
  const auto upgrade_v1_result = registry.register_library(
      upgrade_v1, LibraryPrivilege::kernel);
  auto movable = make_durable_importer(
      "UpgradeResident", 0x88031000U, 0x88031080U, false);
  auto second_movable = make_durable_importer(
      "UpgradeResident", 0x88032000U, 0x88032080U, false);
  const auto movable_result = registry.link_client(
      movable, 0U, LibraryPrivilege::kernel);
  const auto second_movable_result = registry.link_client(
      second_movable, 0U, LibraryPrivilege::kernel);
  check(movable_result.status == FunctionClientRegistrationStatus::linked &&
            second_movable_result.status ==
                FunctionClientRegistrationStatus::linked,
        "upgrade client fixtures did not attach to v1");

  auto upgrade_v2 = make_durable_export(
      "UpgradeResident", 0x0101U,
      psprecomp::baremetal::kLibrarySyscallExport, 0x88030200U);
  const auto upgrade_v2_result = registry.register_library(
      upgrade_v2, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
  check(upgrade_v2_result.status == ResidentRegistrationStatus::registered &&
            get_runtime32(*movable, 0x88031000U) == 0x03e00008U &&
            get_runtime32(*movable, 0x88031004U) ==
                encode_syscall(0x2100U) &&
            get_runtime32(*second_movable, 0x88032000U) == 0x03e00008U &&
            get_runtime32(*second_movable, 0x88032004U) ==
                encode_syscall(0x2100U),
        "weak-version upgrade did not migrate ordinary clients");
  check(registry.release(*upgrade_v2_result.registration) ==
            ResidentReleaseStatus::in_use &&
            registry.unlink_client(*movable_result.registration) &&
            registry.unlink_client(*second_movable_result.registration) &&
            registry.release(*upgrade_v2_result.registration) ==
                ResidentReleaseStatus::released &&
            registry.release(*upgrade_v1_result.registration) ==
                ResidentReleaseStatus::released,
        "upgrade migration ownership or strong-client release changed");

  auto partial_export = make_durable_export(
      "PartialRelease", 0x0100U, 0U, 0x88040100U);
  const auto partial_resident = registry.register_library(
      partial_export, LibraryPrivilege::kernel);
  auto partial_strong = make_durable_importer(
      "PartialRelease", 0x88041000U, 0x88041080U, false);
  auto partial_weak = make_durable_importer(
      "PartialRelease", 0x88042000U, 0x88042080U, true);
  const auto partial_strong_result = registry.link_client(
      partial_strong, 0U, LibraryPrivilege::kernel);
  const auto partial_weak_result = registry.link_client(
      partial_weak, 0U, LibraryPrivilege::kernel);
  check(!registry.can_release(*partial_resident.registration) &&
            registry.release(*partial_resident.registration) ==
                ResidentReleaseStatus::in_use &&
            registry.queued_client_count() == 1U &&
            get_runtime32(*partial_weak, 0x88042000U) == 0x0000054cU &&
            get_runtime32(*partial_weak, 0x88042004U) == 0U &&
            get_runtime32(*partial_strong, 0x88041000U) ==
                encode_direct_jump(0x88040100U),
        "failed release did not detach weak clients before reporting in-use");
  check(registry.unlink_client(*partial_strong_result.registration) &&
            registry.release(*partial_resident.registration) ==
                ResidentReleaseStatus::released &&
            registry.queued_client_count() == 1U,
        "released resident consumed queued weak clients or stayed registered");

  partial_export.attributes = psprecomp::baremetal::kLibraryNoLinkExport;
  partial_export.function_addresses[0] = 0x88040200U;
  const auto partial_retry = registry.register_library(
      partial_export, LibraryPrivilege::kernel);
  check(partial_retry.status == ResidentRegistrationStatus::registered &&
            registry.queued_client_count() == 0U &&
            get_runtime32(*partial_weak, 0x88042000U) ==
                encode_direct_jump(0x88040200U),
        "queued weak client did not retry directly on later registration");
  check(registry.unlink_client(*partial_weak_result.registration) &&
            registry.unregister(*partial_retry.registration),
        "partial-release retry fixtures did not clean up");

  auto fatal_export = make_durable_export(
      "FatalNoLink", 0x0100U,
      psprecomp::baremetal::kLibraryNoLinkExport, 0x88050100U);
  const auto fatal_resident = registry.register_library(
      fatal_export, LibraryPrivilege::kernel);
  auto fatal_weak = make_durable_importer(
      "FatalNoLink", 0x88051000U, 0x88051080U, true);
  const auto fatal_before = fatal_weak->segments[0].bytes;
  const auto fatal_result = registry.link_client(
      fatal_weak, 0U, LibraryPrivilege::kernel);
  check(fatal_result.status == FunctionClientRegistrationStatus::rejected &&
            fatal_result.report.status ==
                FunctionLinkStatus::export_cannot_be_linked &&
            !fatal_result.registration.has_value() &&
            fatal_weak->segments[0].bytes == fatal_before,
        "weak client treated NOLINK as a queueable lookup failure");
  check(registry.unregister(*fatal_resident.registration),
        "fatal NOLINK fixture did not clean up");

  {
    ResidentRegistry local_registry;
    auto local_export = make_durable_export(
        "ResidentLocalDuplicate", 0x0100U, 0U, 0x88051100U);
    const auto local_resident = local_registry.register_library(
        local_export, LibraryPrivilege::kernel);
    auto same_entry = make_durable_importer(
        "ResidentLocalDuplicate", 0x88051200U, 0x88051280U, true);
    const auto kernel_link = local_registry.link_client(
        same_entry, 0U, LibraryPrivilege::kernel);
    const auto user_queue = local_registry.link_client(
        same_entry, 0U, LibraryPrivilege::user);
    const auto queued_duplicate = local_registry.link_client(
        same_entry, 0U, LibraryPrivilege::user);
    check(kernel_link.status == FunctionClientRegistrationStatus::linked &&
              user_queue.status ==
                  FunctionClientRegistrationStatus::weak_queued &&
              queued_duplicate.status ==
                  FunctionClientRegistrationStatus::already_tracked &&
              local_registry.client_count() == 2U &&
              local_registry.queued_client_count() == 1U &&
              get_runtime32(*same_entry, 0x88051200U) == 0x0000054cU,
          "linked client identity was deduplicated outside the normally selected resident");
    check(local_registry.unlink_client(*queued_duplicate.registration) &&
              !local_registry.unlink_client(*user_queue.registration) &&
              local_registry.unlink_client(*kernel_link.registration) &&
              local_registry.unregister(*local_resident.registration),
          "resident-local duplicate fixtures did not clean up");
  }

  {
    ResidentRegistry fallback_registry;
    auto fallback_v1 = make_durable_export(
        "NoReleaseFallback", 0x0100U,
        psprecomp::baremetal::kLibraryWeakExport, 0x88051300U);
    const auto fallback_v1_result = fallback_registry.register_library(
        fallback_v1, LibraryPrivilege::kernel);
    auto fallback_client = make_durable_importer(
        "NoReleaseFallback", 0x88051400U, 0x88051480U, true);
    const auto fallback_client_result = fallback_registry.link_client(
        fallback_client, 0U, LibraryPrivilege::kernel);
    auto fallback_v2 = fallback_v1;
    fallback_v2.version = 0x0101U;
    fallback_v2.function_addresses[0] = 0x88051310U;
    const auto fallback_v2_result = fallback_registry.register_library(
        fallback_v2, LibraryPrivilege::kernel);
    check(fallback_registry.release(*fallback_v2_result.registration) ==
              ResidentReleaseStatus::released &&
              fallback_registry.queued_client_count() == 1U &&
              get_runtime32(*fallback_client, 0x88051400U) == 0x0000054cU,
          "resident release fell back to an older compatible provider");
    auto fallback_v3 = fallback_v1;
    fallback_v3.version = 0x0102U;
    fallback_v3.function_addresses[0] = 0x88051320U;
    const auto fallback_v3_result = fallback_registry.register_library(
        fallback_v3, LibraryPrivilege::kernel);
    check(fallback_registry.queued_client_count() == 0U &&
              get_runtime32(*fallback_client, 0x88051400U) ==
                  encode_direct_jump(0x88051320U),
          "later registration did not retry a release-queued client");
    check(fallback_registry.unlink_client(*fallback_client_result.registration) &&
              fallback_registry.unregister(*fallback_v3_result.registration) &&
              fallback_registry.unregister(*fallback_v1_result.registration),
          "release no-fallback fixtures did not clean up");
  }

  auto shared_stubs = make_durable_importer(
      "SharedStubIdentity", 0x88052000U, 0x88052080U, true);
  auto second_record = shared_stubs->imports[0];
  second_record.runtime_address = 0x88052094U;
  shared_stubs->imports.push_back(second_record);
  const auto shared_first = registry.link_client(
      shared_stubs, 0U, LibraryPrivilege::kernel);
  const auto shared_second = registry.link_client(
      shared_stubs, 1U, LibraryPrivilege::kernel);
  check(shared_first.status ==
            FunctionClientRegistrationStatus::weak_queued &&
            shared_second.status ==
                FunctionClientRegistrationStatus::weak_queued &&
            registry.client_count() == 2U,
        "client dedup used the shared function-stub address instead of entry identity");
  check(registry.unlink_client(*shared_first.registration) &&
            registry.unlink_client(*shared_second.registration),
        "shared-stub identity fixtures did not unlink independently");

  std::weak_ptr<LoadedPrx> retained_importer;
  psprecomp::baremetal::FunctionClientRegistration retained_handle;
  {
    auto caller_importer = make_durable_importer(
        "RetainedImporter", 0x88053000U, 0x88053080U, true);
    retained_importer = caller_importer;
    const auto retained_result = registry.link_client(
        caller_importer, 0U, LibraryPrivilege::kernel);
    check(retained_result.registration.has_value(),
          "retained importer client did not queue");
    retained_handle = *retained_result.registration;
  }
  check(!retained_importer.expired(),
        "registry did not retain durable importer ownership");
  auto retained_export = make_durable_export(
      "RetainedImporter", 0x0100U, 0U, 0x88053100U);
  const auto retained_resident = registry.register_library(
      retained_export, LibraryPrivilege::kernel);
  {
    const auto retained = retained_importer.lock();
    check(retained != nullptr &&
              get_runtime32(*retained, 0x88053000U) ==
                  encode_direct_jump(0x88053100U),
          "late registration could not bind a registry-owned importer");
  }
  check(registry.unlink_client(retained_handle) &&
            registry.unregister(*retained_resident.registration) &&
            retained_importer.expired(),
        "durable importer ownership survived client removal");

  {
    GuestSyscallTable atomic_table(0x2200U, 0x88001000U, 0x88002000U);
    ResidentRegistry atomic_registry(&atomic_table);
    auto atomic_v1 = make_durable_export(
        "AtomicUpgrade", 0x0100U,
        psprecomp::baremetal::kLibraryWeakExport, 0x88060100U);
    const auto atomic_v1_result = atomic_registry.register_library(
        atomic_v1, LibraryPrivilege::kernel);
    auto atomic_first = make_durable_importer(
        "AtomicUpgrade", 0x88061000U, 0x88061080U, false);
    auto atomic_second = make_durable_importer(
        "AtomicUpgrade", 0x88062000U, 0x88062080U, false);
    const auto atomic_first_result = atomic_registry.link_client(
        atomic_first, 0U, LibraryPrivilege::kernel);
    const auto atomic_second_result = atomic_registry.link_client(
        atomic_second, 0U, LibraryPrivilege::kernel);
    const auto first_before = atomic_first->segments[0].bytes;
    atomic_second->segments[0].bytes.resize(4U);
    auto atomic_v2 = make_durable_export(
        "AtomicUpgrade", 0x0101U,
        psprecomp::baremetal::kLibrarySyscallExport, 0x88060200U);
    expect_format_error(
        [&] {
          static_cast<void>(atomic_registry.register_library(
              atomic_v2, LibraryPrivilege::kernel,
              SyscallCountSamples{0U, 0U}));
        },
        "upgrade with a later invalid durable client");
    const auto allocation_probe =
        atomic_table.allocate({0x88060300U}, 0U, 0U);
    check(atomic_registry.size() == 1U &&
              atomic_registry.orphaned_client_count() == 2U &&
              atomic_first->segments[0].bytes == first_before &&
              allocation_probe.has_value() &&
              allocation_probe->relative_start() == 0U,
          "failed upgrade did not preserve machine-order orphaning and range release");
    check(atomic_table.release(*allocation_probe),
          "atomic upgrade allocation probe did not release");
    atomic_second->segments[0].bytes.resize(0x100U, 0U);
    const auto atomic_v2_result = atomic_registry.register_library(
        atomic_v2, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
    check(atomic_v2_result.status == ResidentRegistrationStatus::registered &&
              get_runtime32(*atomic_first, 0x88061000U) ==
                  encode_direct_jump(0x88060100U) &&
              get_runtime32(*atomic_second, 0x88062000U) ==
                  encode_direct_jump(0x88060100U),
          "allocation-failed upgrade unexpectedly restored orphaned clients");
    const auto retried_first = atomic_registry.link_client(
        atomic_first, 0U, LibraryPrivilege::kernel);
    const auto retried_second = atomic_registry.link_client(
        atomic_second, 0U, LibraryPrivilege::kernel);
    check(retried_first.status == FunctionClientRegistrationStatus::linked &&
              retried_second.status == FunctionClientRegistrationStatus::linked &&
              get_runtime32(*atomic_first, 0x88061000U) ==
                  encode_direct_jump(0x88060100U) &&
              get_runtime32(*atomic_second, 0x88062000U) ==
                  encode_direct_jump(0x88060100U),
          "explicit relink did not select the older kernel-compatible provider");
    check(atomic_registry.unlink_client(*retried_first.registration) &&
              atomic_registry.unlink_client(*retried_second.registration) &&
              atomic_registry.unlink_client(*atomic_first_result.registration) &&
              atomic_registry.unlink_client(*atomic_second_result.registration) &&
              atomic_registry.unregister(*atomic_v2_result.registration) &&
              atomic_registry.unregister(*atomic_v1_result.registration),
          "atomic upgrade fixtures did not clean up");
  }

  {
    GuestSyscallTable release_table(0x2300U, 0x88001000U, 0x88002000U);
    ResidentRegistry release_registry(&release_table);
    auto syscall_release = make_durable_export(
        "SyscallPartialRelease", 0x0100U,
        psprecomp::baremetal::kLibrarySyscallExport, 0x88070100U);
    const auto syscall_release_result = release_registry.register_library(
        syscall_release, LibraryPrivilege::kernel,
        SyscallCountSamples{0U, 0U});
    auto syscall_strong = make_durable_importer(
        "SyscallPartialRelease", 0x08871000U, 0x08871080U, false);
    auto syscall_weak = make_durable_importer(
        "SyscallPartialRelease", 0x08872000U, 0x08872080U, true);
    const auto syscall_strong_result = release_registry.link_client(
        syscall_strong, 0U, LibraryPrivilege::user);
    const auto syscall_weak_result = release_registry.link_client(
        syscall_weak, 0U, LibraryPrivilege::user);
    check(release_registry.release(*syscall_release_result.registration) ==
              ResidentReleaseStatus::in_use,
          "syscall partial release did not report strong client in-use");
    const auto retained_range =
        release_table.allocate({0x88070200U}, 0U, 0U);
    check(retained_range.has_value() &&
              retained_range->relative_start() == 2U,
          "failed partial release freed the resident syscall reservation");
    check(release_table.release(*retained_range) &&
              release_registry.unlink_client(*syscall_strong_result.registration) &&
              release_registry.release(*syscall_release_result.registration) ==
                  ResidentReleaseStatus::released &&
              release_registry.unlink_client(*syscall_weak_result.registration),
          "syscall partial-release fixtures did not clean up");
  }

  {
    GuestSyscallTable full_table(0x2400U, 0x88001000U, 0x88002000U);
    ResidentRegistry full_registry(&full_table);
    const auto table_filler = full_table.allocate(
        std::vector<std::uint32_t>(4095U, 0x88080100U), 0U, 0U);
    check(table_filler.has_value() &&
              table_filler->reserved_entries() == 4096U,
          "syscall-table-full upgrade fixture did not fill the table");
    auto full_v1 = make_durable_export(
        "TableFullUpgrade", 0x0100U,
        psprecomp::baremetal::kLibraryWeakExport, 0x88081100U);
    const auto full_v1_result = full_registry.register_library(
        full_v1, LibraryPrivilege::kernel);
    auto full_client = make_durable_importer(
        "TableFullUpgrade", 0x88082000U, 0x88082080U, false);
    const auto full_client_result = full_registry.link_client(
        full_client, 0U, LibraryPrivilege::kernel);
    const auto linked_before = full_client->segments[0].bytes;
    auto full_v2 = make_durable_export(
        "TableFullUpgrade", 0x0101U,
        psprecomp::baremetal::kLibrarySyscallExport, 0x88081200U);
    const auto full_v2_result = full_registry.register_library(
        full_v2, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
    check(full_v2_result.status ==
              ResidentRegistrationStatus::syscall_table_full &&
              !full_v2_result.registration.has_value() &&
              full_registry.size() == 1U &&
              full_registry.orphaned_client_count() == 1U &&
              full_client->segments[0].bytes == linked_before,
          "full syscall table did not orphan migrated clients in firmware order");
    check(full_table.release(*table_filler) &&
              full_registry.unlink_client(*full_client_result.registration) &&
              full_registry.unregister(*full_v1_result.registration),
          "syscall-table-full upgrade fixtures did not clean up");
  }

  auto invalid_identity = make_durable_importer(
      "Identity", 0x88061000U, 0U, true);
  expect_format_error(
      [&] {
        static_cast<void>(registry.link_client(
            invalid_identity, 0U, LibraryPrivilege::kernel));
      },
      "durable client without entry-table identity");
  check(registry.client_count() == 0U &&
            registry.queued_client_count() == 0U,
        "durable lifecycle fixtures leaked client state");
}

void test_resident_cache_updates() {
  auto updates = std::make_shared<RecordingCacheUpdates>();
  GuestSyscallTable syscall_table(0x2500U, 0x88001000U, 0x88002000U);
  ResidentRegistry registry(&syscall_table, updates);

  auto direct_export = make_durable_export(
      "CacheDirect", 0x0100U, 0U, 0x88090100U);
  const auto direct_resident = registry.register_library(
      direct_export, LibraryPrivilege::kernel);
  auto direct_client = make_durable_importer(
      "CacheDirect", 0x88091000U, 0x88091080U, false);
  updates->observed_image = direct_client.get();
  const auto direct_result = registry.link_client(
      direct_client, 0U, LibraryPrivilege::kernel);
  check(updates->events.size() == 1U &&
            updates->observed_words == std::vector<std::uint32_t>{
                                           encode_direct_jump(0x88090100U)},
        "normal link callback did not observe already-patched stubs");
  check_cache_update(updates->events[0],
                     LoadCoreCacheUpdateKind::data_range,
                     0x88091000U, 8U,
                     "normal function-only link cache callback changed");
  const auto direct_duplicate = registry.link_client(
      direct_client, 0U, LibraryPrivilege::kernel);
  check(direct_duplicate.status ==
            FunctionClientRegistrationStatus::already_tracked &&
            updates->events.size() == 1U,
        "linked duplicate emitted a cache callback");
  updates->clear();
  check(registry.unlink_client(*direct_result.registration) &&
            updates->events.empty() &&
            registry.unregister(*direct_resident.registration),
        "explicit unlink emitted a cache callback");

  auto retry_client = make_durable_importer(
      "CacheRetry", 0x88092000U, 0x88092080U, true);
  const auto retry_result = registry.link_client(
      retry_client, 0U, LibraryPrivilege::kernel);
  check(updates->events.size() == 1U,
        "initial weak miss omitted its cache callback");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88092000U, 8U,
                     "initial weak miss cache callback changed");
  const auto queued_duplicate = registry.link_client(
      retry_client, 0U, LibraryPrivilege::kernel);
  check(updates->events.size() == 1U &&
            queued_duplicate.status ==
                FunctionClientRegistrationStatus::already_tracked,
        "queued duplicate emitted a cache callback");
  updates->clear();
  auto retry_export = make_durable_export(
      "CacheRetry", 0x0001U,
      psprecomp::baremetal::kLibraryNoLinkExport, 0x88092100U);
  const auto retry_resident = registry.register_library(
      retry_export, LibraryPrivilege::kernel);
  check(updates->events.size() == 1U,
        "registration retry omitted its cache callback");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88092000U, 8U,
                     "registration retry cache callback changed");
  updates->clear();
  check(registry.unlink_client(*retry_result.registration) &&
            updates->events.empty() &&
            registry.unregister(*retry_resident.registration),
        "registration retry cache fixtures did not clean up");

  auto variable_export = make_durable_export(
      "CacheVariables", 0x0100U, 0U, 0x88093100U);
  variable_export.variable_nids = {0x20202020U};
  variable_export.variable_addresses = {0x88093200U};
  const auto variable_resident = registry.register_library(
      variable_export, LibraryPrivilege::kernel);
  auto variable_client = make_durable_importer(
      "CacheVariables", 0x88093000U, 0x88093080U, true);
  variable_client->imports[0].variable_nids = {0x20202020U};
  variable_client->imports[0].variable_relocation_addresses = {0x88093040U};
  put32(variable_client->segments[0].bytes, 0x40U, 0U);
  updates->clear();
  const auto variable_result = registry.link_client(
      variable_client, 0U, LibraryPrivilege::kernel);
  check(updates->events.size() == 2U,
        "variable-bearing normal link callback count changed");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::all,
                     0U, 0U,
                     "direct variable link omitted its internal all update");
  check_cache_update(updates->events[1],
                     LoadCoreCacheUpdateKind::data_all, 0U, 0U,
                     "variable-bearing normal link did not use data-all");
  updates->clear();
  check(registry.release(*variable_resident.registration) ==
            ResidentReleaseStatus::released &&
            updates->events.size() == 2U,
        "variable-bearing weak release callback count changed");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88093000U, 8U,
                     "weak release did not flush the function range first");
  check_cache_update(updates->events[1], LoadCoreCacheUpdateKind::all,
                     0U, 0U,
                     "variable-bearing weak release omitted its later all update");
  updates->clear();
  const auto variable_retry_resident = registry.register_library(
      variable_export, LibraryPrivilege::kernel);
  check(updates->events.size() == 2U,
        "variable-bearing registration retry callback count changed");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::all,
                     0U, 0U,
                     "direct retry omitted its internal all update");
  check_cache_update(updates->events[1], LoadCoreCacheUpdateKind::all,
                     0U, 0U,
                     "variable-bearing registration retry did not use outer all-cache");
  updates->clear();
  check(registry.unlink_client(*variable_result.registration) &&
            updates->events.empty() &&
            registry.unregister(*variable_retry_resident.registration),
        "queued explicit unlink emitted a cache callback");

  auto extended_export = make_durable_export(
      "CacheExtendedVariables", 0x0100U, 0U, 0x88093500U);
  extended_export.variable_nids = {0x30303030U};
  extended_export.variable_addresses = {0x88093600U};
  const auto extended_resident = registry.register_library(
      extended_export, LibraryPrivilege::kernel);
  auto extended_client = make_durable_importer(
      "CacheExtendedVariables", 0x88093400U, 0x88093480U, true);
  extended_client->imports[0].entry_length_words = 7U;
  extended_client->imports[0].alternate_variable_count_word = 1U;
  extended_client->imports[0].variable_nids = {0x30303030U};
  extended_client->imports[0].variable_relocation_addresses = {0x88093440U};
  extended_client->imports[0].variable_stubs = 0x88093450U;
  put32(extended_client->segments[0].bytes, 0x40U, 0U);
  updates->clear();
  const auto extended_result = registry.link_client(
      extended_client, 0U, LibraryPrivilege::kernel);
  check(extended_result.variable_report.status ==
            VariableRelocationStatus::applied &&
            updates->events.size() == 1U,
        "extended-only variables changed the normal callback count");
  check_cache_update(updates->events[0],
                     LoadCoreCacheUpdateKind::data_range,
                     0x88093400U, 8U,
                     "extended-only variables incorrectly selected data-all");
  updates->clear();
  check(registry.release(*extended_resident.registration) ==
            ResidentReleaseStatus::released &&
            updates->events.size() == 1U,
        "extended-only weak release changed the callback count");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88093400U, 8U,
                     "extended-only weak release incorrectly selected all");
  updates->clear();
  const auto extended_retry = registry.register_library(
      extended_export, LibraryPrivilege::kernel);
  check(updates->events.size() == 1U,
        "extended-only registration retry changed the callback count");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88093400U, 8U,
                     "extended-only registration retry incorrectly selected all");
  updates->clear();
  check(registry.unlink_client(*extended_result.registration) &&
            registry.unregister(*extended_retry.registration),
        "extended-only cache fixtures did not clean up");

  auto soft_variable_export = make_durable_export(
      "CacheSoftVariables", 0x0100U, 0U, 0x88093700U);
  const auto soft_variable_resident = registry.register_library(
      soft_variable_export, LibraryPrivilege::kernel);
  auto soft_variable_client = make_durable_importer(
      "CacheSoftVariables", 0x88093800U, 0x88093880U, false);
  soft_variable_client->imports[0].variable_nids = {0x40404040U};
  soft_variable_client->imports[0].variable_relocation_addresses = {
      0x88093840U};
  put32(soft_variable_client->segments[0].bytes, 0x40U, 0U);
  updates->clear();
  const auto soft_variable_result = registry.link_client(
      soft_variable_client, 0U, LibraryPrivilege::kernel);
  check(soft_variable_result.variable_report.status ==
            VariableRelocationStatus::insufficient_resident_variables &&
            updates->events.size() == 2U &&
            updates->events[0].kind == LoadCoreCacheUpdateKind::all &&
            updates->events[1].kind == LoadCoreCacheUpdateKind::data_all,
        "direct variable soft failure suppressed raw-count cache callbacks");
  updates->clear();
  check(registry.unlink_client(*soft_variable_result.registration) &&
            registry.unregister(*soft_variable_resident.registration),
        "variable soft-failure cache fixtures did not clean up");

  auto syscall_variable_export = make_durable_export(
      "CacheSyscallVariables", 0x0100U,
      static_cast<std::uint16_t>(
          psprecomp::baremetal::kLibraryWeakExport |
          psprecomp::baremetal::kLibrarySyscallExport),
      0x88093900U);
  syscall_variable_export.variable_nids = {0x50505050U};
  syscall_variable_export.variable_addresses = {0x88093980U};
  const auto syscall_variable_resident = registry.register_library(
      syscall_variable_export, LibraryPrivilege::kernel,
      SyscallCountSamples{0U, 0U});
  auto syscall_variable_client = make_durable_importer(
      "CacheSyscallVariables", 0x08893000U, 0x08893080U, true);
  syscall_variable_client->imports[0].variable_nids = {0x50505050U};
  syscall_variable_client->imports[0].variable_relocation_addresses = {
      0x08893040U};
  put32(syscall_variable_client->segments[0].bytes, 0x40U, 0U);
  updates->clear();
  const auto syscall_variable_result = registry.link_client(
      syscall_variable_client, 0U, LibraryPrivilege::user);
  check(syscall_variable_result.variable_report.status ==
            VariableRelocationStatus::skipped_syscall_export &&
            updates->events.size() == 1U &&
            updates->events[0].kind == LoadCoreCacheUpdateKind::data_all,
        "syscall variable link emitted an internal all-cache callback");
  updates->clear();
  check(registry.release(*syscall_variable_resident.registration) ==
            ResidentReleaseStatus::released &&
            updates->events.size() == 2U &&
            updates->events[0].kind == LoadCoreCacheUpdateKind::range &&
            updates->events[1].kind == LoadCoreCacheUpdateKind::all,
        "syscall variable release callback sequence changed");
  updates->clear();
  check(registry.unlink_client(*syscall_variable_result.registration),
        "syscall variable cache fixtures leaked their queued client");

  auto migration_v1 = make_durable_export(
      "CacheMigration", 0x0100U,
      psprecomp::baremetal::kLibraryWeakExport, 0x88094100U);
  const auto migration_v1_result = registry.register_library(
      migration_v1, LibraryPrivilege::kernel);
  auto migration_client = make_durable_importer(
      "CacheMigration", 0x88094000U, 0x88094080U, false);
  const auto migration_client_result = registry.link_client(
      migration_client, 0U, LibraryPrivilege::kernel);
  updates->clear();
  auto migration_v2 = migration_v1;
  migration_v2.version = 0x0101U;
  migration_v2.function_addresses[0] = 0x88094200U;
  const auto migration_v2_result = registry.register_library(
      migration_v2, LibraryPrivilege::kernel);
  check(updates->events.size() == 1U,
        "weak-provider migration omitted its cache callback");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88094000U, 8U,
                     "weak-provider migration cache callback changed");
  updates->clear();
  check(registry.unlink_client(*migration_client_result.registration) &&
            updates->events.empty() &&
            registry.unregister(*migration_v2_result.registration) &&
            registry.unregister(*migration_v1_result.registration),
        "migration cache fixtures did not clean up");

  auto partial_export = make_durable_export(
      "CachePartialRelease", 0x0100U, 0U, 0x88095100U);
  const auto partial_resident = registry.register_library(
      partial_export, LibraryPrivilege::kernel);
  auto partial_strong = make_durable_importer(
      "CachePartialRelease", 0x88095200U, 0x88095280U, false);
  auto partial_weak = make_durable_importer(
      "CachePartialRelease", 0x88095300U, 0x88095380U, true);
  const auto partial_strong_result = registry.link_client(
      partial_strong, 0U, LibraryPrivilege::kernel);
  const auto partial_weak_result = registry.link_client(
      partial_weak, 0U, LibraryPrivilege::kernel);
  updates->clear();
  check(registry.release(*partial_resident.registration) ==
            ResidentReleaseStatus::in_use &&
            updates->events.size() == 1U,
        "failed release did not preserve weak-first cache callbacks");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88095300U, 8U,
                     "partial-release weak callback range changed");
  updates->clear();
  check(registry.unlink_client(*partial_strong_result.registration) &&
            registry.release(*partial_resident.registration) ==
                ResidentReleaseStatus::released &&
            registry.unlink_client(*partial_weak_result.registration) &&
            updates->events.empty(),
        "partial-release cache fixtures did not clean up");

  auto fatal_export = make_durable_export(
      "CacheFatal", 0x0100U,
      psprecomp::baremetal::kLibraryNoLinkExport, 0x88096100U);
  const auto fatal_resident = registry.register_library(
      fatal_export, LibraryPrivilege::kernel);
  auto fatal_client = make_durable_importer(
      "CacheFatal", 0x88096000U, 0x88096080U, true);
  updates->clear();
  const auto fatal_result = registry.link_client(
      fatal_client, 0U, LibraryPrivilege::kernel);
  check(fatal_result.status == FunctionClientRegistrationStatus::rejected &&
            updates->events.empty() &&
            registry.unregister(*fatal_resident.registration),
        "rejected client emitted a cache callback");

  auto synchronous_export = make_durable_export(
      "CacheSynchronous", 0x0100U, 0U, 0x88097100U);
  const auto synchronous_resident = registry.register_library(
      synchronous_export, LibraryPrivilege::kernel);
  auto synchronous = make_durable_importer(
      "CacheSynchronous", 0x88097000U, 0x88097080U, false);
  updates->clear();
  const auto synchronous_report = registry.link_imports(
      *synchronous, 0U, LibraryPrivilege::kernel);
  check(synchronous_report.status == FunctionLinkStatus::linked &&
            updates->events.size() == 1U,
        "synchronous registry link bypassed cache callbacks");
  check_cache_update(updates->events[0],
                     LoadCoreCacheUpdateKind::data_range,
                     0x88097000U, 8U,
                     "synchronous normal link cache callback changed");
  check(registry.unregister(*synchronous_resident.registration),
        "synchronous cache fixture did not clean up");

  auto order_first = make_durable_importer(
      "CacheTraversalOrder", 0x88099000U, 0x88099080U, true);
  auto order_second = make_durable_importer(
      "CacheTraversalOrder", 0x8809a000U, 0x8809a080U, true);
  const auto order_first_result = registry.link_client(
      order_first, 0U, LibraryPrivilege::kernel);
  const auto order_second_result = registry.link_client(
      order_second, 0U, LibraryPrivilege::kernel);
  updates->clear();
  auto order_export = make_durable_export(
      "CacheTraversalOrder", 0x0100U, 0U, 0x88099100U);
  const auto order_resident = registry.register_library(
      order_export, LibraryPrivilege::kernel);
  check(updates->events.size() == 2U,
        "multi-client registration callback count changed");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88099000U, 8U,
                     "registration callback traversal order changed at first client");
  check_cache_update(updates->events[1], LoadCoreCacheUpdateKind::range,
                     0x8809a000U, 8U,
                     "registration callback traversal order changed at second client");
  updates->clear();
  check(registry.unlink_client(*order_first_result.registration) &&
            registry.unlink_client(*order_second_result.registration) &&
            updates->events.empty() &&
            registry.unregister(*order_resident.registration),
        "registration callback order fixtures did not clean up");

  {
    auto failed_updates = std::make_shared<RecordingCacheUpdates>();
    GuestSyscallTable full_table(0x2600U, 0x88001000U, 0x88002000U);
    ResidentRegistry full_registry(&full_table, failed_updates);
    const auto filler = full_table.allocate(
        std::vector<std::uint32_t>(4095U, 0x8809b100U), 0U, 0U);
    auto full_v1 = make_durable_export(
        "CacheFailedUpgrade", 0x0100U,
        psprecomp::baremetal::kLibraryWeakExport, 0x8809b200U);
    const auto full_v1_result = full_registry.register_library(
        full_v1, LibraryPrivilege::kernel);
    auto full_client = make_durable_importer(
        "CacheFailedUpgrade", 0x8809c000U, 0x8809c080U, false);
    const auto full_client_result = full_registry.link_client(
        full_client, 0U, LibraryPrivilege::kernel);
    failed_updates->clear();
    auto full_v2 = make_durable_export(
        "CacheFailedUpgrade", 0x0101U,
        psprecomp::baremetal::kLibrarySyscallExport, 0x8809b300U);
    const auto full_v2_result = full_registry.register_library(
        full_v2, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
    check(filler.has_value() &&
              full_v2_result.status ==
                  ResidentRegistrationStatus::syscall_table_full &&
              failed_updates->events.empty(),
          "allocation-failed migration emitted a cache callback");
    check(full_table.release(*filler) &&
              full_registry.unlink_client(*full_client_result.registration) &&
              full_registry.unregister(*full_v1_result.registration),
          "failed-upgrade cache fixtures did not clean up");
  }

  {
    auto reentrant = std::make_shared<ReentrantCacheUpdates>();
    reentrant->probe.name = "ForbiddenReentry";
    ResidentRegistry guarded_registry(nullptr, reentrant);
    reentrant->registry = &guarded_registry;
    auto guarded_client = make_durable_importer(
        "GuardedCacheCallback", 0x8809d000U, 0x8809d080U, true);
    const auto guarded_result = guarded_registry.link_client(
        guarded_client, 0U, LibraryPrivilege::kernel);
    check(reentrant->attempted && reentrant->rejected &&
              !reentrant->unexpected_error &&
              guarded_registry.size() == 0U &&
              guarded_registry.client_count() == 1U,
          "cache callback reentry was not rejected before registry mutation");
    check(guarded_registry.unlink_client(*guarded_result.registration),
          "cache callback reentry fixture did not clean up");
  }

  auto zero_functions = make_durable_importer(
      "CacheZeroRange", 0x88098000U, 0x88098080U, true);
  zero_functions->imports[0].function_nids.clear();
  updates->clear();
  const auto zero_result = registry.link_client(
      zero_functions, 0U, LibraryPrivilege::kernel);
  check(updates->events.size() == 1U,
        "zero-function weak client omitted its range callback");
  check_cache_update(updates->events[0], LoadCoreCacheUpdateKind::range,
                     0x88098000U, 0U,
                     "zero-function cache callback did not preserve zero size");
  updates->clear();
  check(registry.unlink_client(*zero_result.registration) &&
            updates->events.empty() && registry.client_count() == 0U,
        "cache callback fixtures leaked client state");
}

void test_variable_relocations() {
  constexpr std::uint32_t kBase = 0x08800000U;
  constexpr std::uint32_t kStream = kBase + 0x200U;
  constexpr std::uint32_t kExported = 0x00018020U;
  const auto descriptor = [](std::uint32_t type, std::uint32_t target) {
    return (type << 26U) | ((target & 0x0fffffffU) >> 2U);
  };

  LoadedPrx importer;
  importer.segments.push_back(
      LoadedSegment{kBase, std::vector<std::uint8_t>(0x300U),
                    0U, 0U, 0U, std::nullopt});
  put32(importer.segments[0].bytes, 0x40U, 0xfffffff0U);
  put32(importer.segments[0].bytes, 0x44U, 0x3c010001U);
  put32(importer.segments[0].bytes, 0x48U, 0x3c020777U);
  put32(importer.segments[0].bytes, 0x4cU, 0x2421fff0U);
  put32(importer.segments[0].bytes, 0x50U, 0x24428000U);
  put32(importer.segments[0].bytes, 0x200U,
        descriptor(2U, kBase + 0x40U));
  put32(importer.segments[0].bytes, 0x204U,
        descriptor(5U, kBase + 0x44U));
  put32(importer.segments[0].bytes, 0x208U,
        descriptor(5U, kBase + 0x48U));
  put32(importer.segments[0].bytes, 0x20cU,
        descriptor(6U, kBase + 0x4cU));
  put32(importer.segments[0].bytes, 0x210U,
        descriptor(6U, kBase + 0x50U));
  put32(importer.segments[0].bytes, 0x214U,
        descriptor(17U, kBase + 0x2f0U));
  put32(importer.segments[0].bytes, 0x218U, 0U);

  psprecomp::baremetal::ImportLibrary imports;
  imports.name = "VariableGolden";
  imports.variable_nids = {0x11111111U};
  imports.variable_relocation_addresses = {kStream};
  importer.imports.push_back(imports);

  psprecomp::baremetal::ExportLibrary exports;
  exports.name = "VariableGolden";
  exports.variable_nids = {0x11111111U};
  exports.variable_addresses = {kExported};
  const ResidentLibrary resident{&exports, LibraryPrivilege::user, nullptr,
                                 nullptr};

  const auto link_plan = prepare_variable_relocations(
      importer, 0U, resident, LibraryPrivilege::user,
      VariableRelocationMode::link);
  check(link_plan.status() == VariableRelocationStatus::applied &&
            link_plan.report().variable_stubs == 1U &&
            link_plan.report().target_writes == 5U,
        "variable relocation preparation report changed");
  const auto link_report =
      apply_prepared_variable_relocations(importer, link_plan);
  check(link_report.status == VariableRelocationStatus::applied &&
            get_runtime32(importer, kBase + 0x40U) == 0x00018010U &&
            get_runtime32(importer, kBase + 0x44U) == 0x3c010003U &&
            get_runtime32(importer, kBase + 0x48U) == 0x3c020003U &&
            get_runtime32(importer, kBase + 0x4cU) == 0x24218010U &&
            get_runtime32(importer, kBase + 0x50U) == 0x24420020U,
        "R32/HI16/LO16 variable link diverged from LoadCore");

  const auto unlink_plan = prepare_variable_relocations(
      importer, 0U, resident, LibraryPrivilege::user,
      VariableRelocationMode::unlink);
  static_cast<void>(apply_prepared_variable_relocations(importer, unlink_plan));
  check(get_runtime32(importer, kBase + 0x40U) == 0xfffffff0U &&
            get_runtime32(importer, kBase + 0x44U) == 0x3c010001U &&
            get_runtime32(importer, kBase + 0x48U) == 0x3c020001U &&
            get_runtime32(importer, kBase + 0x4cU) == 0x2421fff0U &&
            get_runtime32(importer, kBase + 0x50U) == 0x24428000U,
        "grouped-HI unlink no longer preserves LoadCore's first-HI behavior");

  auto soft = importer;
  soft.imports[0].variable_nids.push_back(0x22222222U);
  soft.imports[0].variable_relocation_addresses.push_back(kStream);
  auto soft_exports = exports;
  soft_exports.variable_nids.push_back(0x33333333U);
  soft_exports.variable_addresses.push_back(0x12345678U);
  const auto soft_plan = prepare_variable_relocations(
      soft, 0U,
      ResidentLibrary{&soft_exports, LibraryPrivilege::user, nullptr, nullptr},
      LibraryPrivilege::user, VariableRelocationMode::link);
  check(soft_plan.status() == VariableRelocationStatus::missing_variable_nid,
        "missing variable NID stopped being a batch soft failure");

  auto short_exports = exports;
  auto short_importer = soft;
  const auto short_plan = prepare_variable_relocations(
      short_importer, 0U,
      ResidentLibrary{&short_exports, LibraryPrivilege::user, nullptr,
                      nullptr},
      LibraryPrivilege::user, VariableRelocationMode::link);
  check(short_plan.status() ==
            VariableRelocationStatus::insufficient_resident_variables,
        "insufficient resident variable count stopped soft-failing");

  auto null_table = importer;
  null_table.imports[0].entry_length_words = 6U;
  null_table.imports[0].variable_stub_count = 1U;
  null_table.imports[0].variable_stubs = 0U;
  const auto null_plan = prepare_variable_relocations(
      null_table, 0U, resident, LibraryPrivilege::user,
      VariableRelocationMode::link);
  check(null_plan.status() == VariableRelocationStatus::null_variable_table,
        "null parsed variable table stopped soft-failing");

  auto illegal = importer;
  illegal.imports[0].variable_relocation_addresses[0] = 0x88001000U;
  const auto illegal_plan = prepare_variable_relocations(
      illegal, 0U, resident, LibraryPrivilege::user,
      VariableRelocationMode::link);
  check(illegal_plan.status() ==
            VariableRelocationStatus::illegal_user_relocation_stream,
        "kernel relocation stream stopped soft-failing for a user client");

  auto malformed = importer;
  put32(malformed.segments[0].bytes, 0x200U,
        descriptor(2U, kBase + 0x1000U));
  put32(malformed.segments[0].bytes, 0x204U, 0U);
  const auto before = get_runtime32(malformed, kBase + 0x40U);
  expect_format_error(
      [&] {
        static_cast<void>(prepare_variable_relocations(
            malformed, 0U, resident, LibraryPrivilege::user,
            VariableRelocationMode::link));
      },
      "out-of-image variable relocation target");
  check(get_runtime32(malformed, kBase + 0x40U) == before,
        "variable structural preflight modified a target");

  auto multi_stream = importer;
  multi_stream.imports[0].variable_nids.push_back(0x22222222U);
  multi_stream.imports[0].variable_relocation_addresses.push_back(
      kBase + 0x220U);
  put32(multi_stream.segments[0].bytes, 0x220U,
        descriptor(2U, kBase + 0x1000U));
  put32(multi_stream.segments[0].bytes, 0x224U, 0U);
  auto multi_exports = exports;
  multi_exports.variable_nids.push_back(0x22222222U);
  multi_exports.variable_addresses.push_back(0x200U);
  const auto multi_before = get_runtime32(multi_stream, kBase + 0x40U);
  expect_format_error(
      [&] {
        static_cast<void>(prepare_variable_relocations(
            multi_stream, 0U,
            ResidentLibrary{&multi_exports, LibraryPrivilege::user, nullptr,
                            nullptr},
            LibraryPrivilege::user, VariableRelocationMode::link));
      },
      "later malformed variable stream");
  check(get_runtime32(multi_stream, kBase + 0x40U) == multi_before,
        "later malformed stream allowed an earlier variable write");

  auto terminal_hi = importer;
  put32(terminal_hi.segments[0].bytes, 0x200U,
        descriptor(5U, kBase + 0x44U));
  put32(terminal_hi.segments[0].bytes, 0x204U, 0U);
  expect_format_error(
      [&] {
        static_cast<void>(prepare_variable_relocations(
            terminal_hi, 0U, resident, LibraryPrivilege::user,
            VariableRelocationMode::link));
      },
      "terminal HI16 region-base read");

  GuestSyscallTable syscall_table(0x2a00U, 0x88001000U, 0x88002000U);
  auto syscall_exports = exports;
  syscall_exports.attributes = psprecomp::baremetal::kLibrarySyscallExport;
  const auto allocation = syscall_table.allocate({}, 0U, 0U);
  check(allocation.has_value(), "variable syscall fixture allocation failed");
  const ResidentLibrary syscall_resident{&syscall_exports,
                                         LibraryPrivilege::kernel,
                                         &syscall_table, &*allocation};
  const auto skipped = prepare_variable_relocations(
      importer, 0U, syscall_resident, LibraryPrivilege::user,
      VariableRelocationMode::link);
  check(skipped.status() ==
            VariableRelocationStatus::skipped_syscall_export,
        "syscall variable link was not skipped");
  const auto syscall_unlink = prepare_variable_relocations(
      importer, 0U, syscall_resident, LibraryPrivilege::user,
      VariableRelocationMode::unlink);
  check(syscall_unlink.status() == VariableRelocationStatus::applied,
        "syscall variable unlink was incorrectly skipped");

  LoadedPrx transitions;
  transitions.segments.push_back(
      LoadedSegment{kBase, std::vector<std::uint8_t>(0x100U),
                    0U, 0U, 0U, std::nullopt});
  put32(transitions.segments[0].bytes, 0x20U, 0x10U);
  put32(transitions.segments[0].bytes, 0x40U,
        descriptor(2U, kBase + 0x20U));
  put32(transitions.segments[0].bytes, 0x44U, 0U);
  auto transition_import = imports;
  transition_import.variable_relocation_addresses = {kBase + 0x40U};
  transitions.imports.push_back(transition_import);
  auto direct_transition_exports = exports;
  direct_transition_exports.variable_addresses = {0x100U};
  const ResidentLibrary direct_transition{
      &direct_transition_exports, LibraryPrivilege::user, nullptr, nullptr};
  const auto apply_transition = [&](const ResidentLibrary& provider,
                                    VariableRelocationMode mode) {
    const auto plan = prepare_variable_relocations(
        transitions, 0U, provider, LibraryPrivilege::user, mode);
    static_cast<void>(
        apply_prepared_variable_relocations(transitions, plan));
  };
  apply_transition(direct_transition, VariableRelocationMode::link);
  apply_transition(syscall_resident, VariableRelocationMode::link);
  apply_transition(syscall_resident, VariableRelocationMode::unlink);
  check(get_runtime32(transitions, kBase + 0x20U) == 0xfffe80f0U,
        "direct-to-syscall release stopped retaining the old delta");
  put32(transitions.segments[0].bytes, 0x20U, 0x10U);
  apply_transition(syscall_resident, VariableRelocationMode::link);
  apply_transition(direct_transition, VariableRelocationMode::link);
  apply_transition(direct_transition, VariableRelocationMode::unlink);
  check(get_runtime32(transitions, kBase + 0x20U) == 0x10U,
        "syscall-to-direct release did not restore the original word");
  apply_transition(syscall_resident, VariableRelocationMode::link);
  apply_transition(syscall_resident, VariableRelocationMode::unlink);
  check(get_runtime32(transitions, kBase + 0x20U) == 0xfffe7ff0U,
        "syscall-to-syscall release stopped subtracting an unapplied value");
  check(syscall_table.release(*allocation),
        "variable syscall fixture allocation leaked");
}

void test_variable_client_lifecycle() {
  constexpr std::uint32_t kBase = 0x880a0000U;
  constexpr std::uint32_t kTarget = kBase + 0x40U;
  constexpr std::uint32_t kStream = kBase + 0x60U;
  const auto descriptor = [](std::uint32_t type, std::uint32_t target) {
    return (type << 26U) | ((target & 0x0fffffffU) >> 2U);
  };
  const auto make_client = [&] (const std::string& name,
                                bool weak) {
    auto client = make_durable_importer(name, kBase, kBase + 0x80U, weak);
    client->imports[0].variable_nids = {0x20202020U};
    client->imports[0].variable_relocation_addresses = {kStream};
    put32(client->segments[0].bytes, 0x40U, 0x10U);
    put32(client->segments[0].bytes, 0x60U, descriptor(2U, kTarget));
    put32(client->segments[0].bytes, 0x64U, 0U);
    return client;
  };
  const auto make_export = [](const std::string& name, std::uint16_t version,
                              std::uint16_t attributes,
                              std::uint32_t value) {
    auto library = make_durable_export(name, version, attributes,
                                       0x880b0000U + version);
    library.variable_nids = {0x20202020U};
    library.variable_addresses = {value};
    return library;
  };

  {
    ResidentRegistry registry;
    auto v1 = make_export("VariableMigration", 0x0100U,
                          psprecomp::baremetal::kLibraryWeakExport, 0x100U);
    const auto v1_result = registry.register_library(
        v1, LibraryPrivilege::kernel);
    auto client = make_client("VariableMigration", true);
    const auto client_result = registry.link_client(
        client, 0U, LibraryPrivilege::kernel);
    check(client_result.variable_report.status ==
              VariableRelocationStatus::applied &&
              get_runtime32(*client, kTarget) == 0x110U,
          "initial durable variable link did not add the provider value");
    auto v2 = make_export("VariableMigration", 0x0101U,
                          psprecomp::baremetal::kLibraryWeakExport, 0x200U);
    const auto v2_result = registry.register_library(
        v2, LibraryPrivilege::kernel);
    check(v2_result.status == ResidentRegistrationStatus::registered &&
              get_runtime32(*client, kTarget) == 0x310U,
          "direct migration subtracted the old variable provider");
    check(registry.release(*v2_result.registration) ==
              ResidentReleaseStatus::released &&
              get_runtime32(*client, kTarget) == 0x110U,
          "weak release did not subtract only the current provider");
    check(registry.unlink_client(*client_result.registration) &&
              get_runtime32(*client, kTarget) == 0x110U &&
              registry.unregister(*v1_result.registration),
          "queued explicit unlink cleaned a preserved variable delta");
  }

  {
    ResidentRegistry registry;
    auto direct = make_export("VariableExplicit", 0x0100U, 0U, 0x100U);
    const auto resident = registry.register_library(
        direct, LibraryPrivilege::kernel);
    auto client = make_client("VariableExplicit", false);
    const auto linked = registry.link_client(
        client, 0U, LibraryPrivilege::kernel);
    check(get_runtime32(*client, kTarget) == 0x110U &&
              registry.unlink_client(*linked.registration) &&
              get_runtime32(*client, kTarget) == 0x110U &&
              registry.unregister(*resident.registration),
          "explicit unlink reversed variable relocations");
  }

  {
    GuestSyscallTable table(0x2b00U, 0x88001000U, 0x88002000U);
    ResidentRegistry registry(&table);
    auto syscall = make_export(
        "VariableSyscallRelease", 0x0100U,
        static_cast<std::uint16_t>(
            psprecomp::baremetal::kLibraryWeakExport |
            psprecomp::baremetal::kLibrarySyscallExport),
        0x200U);
    const auto resident = registry.register_library(
        syscall, LibraryPrivilege::kernel, SyscallCountSamples{0U, 0U});
    constexpr std::uint32_t kUserBase = 0x088a0000U;
    constexpr std::uint32_t kUserTarget = kUserBase + 0x40U;
    constexpr std::uint32_t kUserStream = kUserBase + 0x60U;
    auto client = make_durable_importer(
        "VariableSyscallRelease", kUserBase, kUserBase + 0x80U, true);
    client->imports[0].variable_nids = {0x20202020U};
    client->imports[0].variable_relocation_addresses = {kUserStream};
    put32(client->segments[0].bytes, 0x40U, 0x10U);
    put32(client->segments[0].bytes, 0x60U,
          descriptor(2U, kUserTarget));
    put32(client->segments[0].bytes, 0x64U, 0U);
    const auto linked = registry.link_client(
        client, 0U, LibraryPrivilege::user);
    check(linked.variable_report.status ==
              VariableRelocationStatus::skipped_syscall_export &&
              get_runtime32(*client, kUserTarget) == 0x10U,
          "syscall client unexpectedly linked variables");
    check(registry.release(*resident.registration) ==
              ResidentReleaseStatus::released &&
              get_runtime32(*client, kUserTarget) == 0xfffffe10U,
          "syscall weak release did not subtract an unapplied variable");
    check(registry.unlink_client(*linked.registration),
          "syscall weak-release fixture leaked its queued client");
  }

  {
    ResidentRegistry registry;
    auto direct = make_export("VariablePreflight", 0x0100U, 0U, 0x100U);
    const auto resident = registry.register_library(
        direct, LibraryPrivilege::kernel);
    auto malformed = make_client("VariablePreflight", false);
    put32(malformed->segments[0].bytes, 0x60U,
          descriptor(2U, kBase + 0x1000U));
    const auto original_stub = get_runtime32(*malformed, kBase);
    expect_format_error(
        [&] {
          static_cast<void>(registry.link_client(
              malformed, 0U, LibraryPrivilege::kernel));
        },
        "durable variable preflight before function mutation");
    check(get_runtime32(*malformed, kBase) == original_stub &&
              get_runtime32(*malformed, kTarget) == 0x10U &&
              registry.client_count() == 0U &&
              registry.unregister(*resident.registration),
          "malformed durable variable stream left partial client mutation");
  }

  {
    ResidentRegistry registry;
    auto parsed_user = make_durable_importer(
        "InvalidUserImportPointers", 0x088c0000U, 0x088c0080U, true);
    parsed_user->imports[0].entry_length_words = 6U;
    parsed_user->imports[0].name_address = 0x88001000U;
    parsed_user->imports[0].nid_table_address = 0x088c0040U;
    parsed_user->imports[0].variable_stubs = 0U;
    const auto original_stub = get_runtime32(*parsed_user, 0x088c0000U);
    expect_format_error(
        [&] {
          static_cast<void>(registry.link_client(
              parsed_user, 0U, LibraryPrivilege::user));
        },
        "parsed user import with kernel metadata pointer");
    check(get_runtime32(*parsed_user, 0x088c0000U) == original_stub &&
              registry.client_count() == 0U,
          "illegal user import pointer allocated or mutated a client");
  }
}

void test_function_linker() {
  constexpr std::uint32_t kBase = 0x88000000U;
  constexpr std::uint32_t kStub = kBase + 0x20U;
  LoadedPrx importer;
  importer.segments.push_back(
      LoadedSegment{kBase, std::vector<std::uint8_t>(0x80U),
                    0U, 0U, 0U, std::nullopt});
  put32(importer.segments[0].bytes, 0x20U, 0x03e00008U);
  put32(importer.segments[0].bytes, 0x24U, 0x24020001U);
  put32(importer.segments[0].bytes, 0x28U, 0x03e00008U);
  put32(importer.segments[0].bytes, 0x2cU, 0x24030002U);
  psprecomp::baremetal::ImportLibrary imports;
  imports.name = "GoldenLibrary";
  imports.version = 0x0102U;
  imports.function_nids = {0x11111111U, 0x22222222U};
  imports.variable_nids = {0x33333333U};
  imports.function_stubs = kStub;
  importer.imports.push_back(imports);

  psprecomp::baremetal::ExportLibrary direct;
  direct.name = "GoldenLibrary";
  direct.version = 0x0103U;
  direct.function_nids = {0x11111111U};
  direct.function_addresses = {0x88012344U};
  const auto direct_report = link_function_imports(
      importer, 0U, LibraryPrivilege::kernel,
      {{&direct, LibraryPrivilege::kernel, {}}});
  check(direct_report.status == FunctionLinkStatus::linked &&
            direct_report.direct_stubs == 1U &&
            direct_report.unresolved_stubs == 1U &&
            direct_report.pending_variable_stubs == 1U &&
            get_runtime32(importer, kStub) == encode_direct_jump(0x88012344U) &&
            get_runtime32(importer, kStub + 4U) == 0x24020001U &&
            get_runtime32(importer, kStub + 8U) == 0x0000054cU &&
            get_runtime32(importer, kStub + 12U) == 0U,
        "direct function link did not preserve delay slot or reject missing NID");

  direct.attributes = psprecomp::baremetal::kLibrarySyscallExport;
  GuestSyscallTable syscall_table(0x2000U, 0x88001000U, 0x88002000U);
  const auto syscall_allocation_result =
      syscall_table.allocate(direct.function_addresses, 0U, 0U);
  check(syscall_allocation_result.has_value(),
        "linker fixture syscall allocation failed");
  const auto syscall_allocation = *syscall_allocation_result;
  const auto syscall_index = syscall_allocation.function_indices().front();
  const auto mismatched_result =
      syscall_table.allocate({0x88099998U}, 0U, 0U);
  check(mismatched_result.has_value(),
        "mismatched syscall allocation fixture failed");
  const auto mismatched = *mismatched_result;
  put32(importer.segments[0].bytes, 0x20U, 0xaaaaaaa1U);
  put32(importer.segments[0].bytes, 0x24U, 0xbbbbbbb2U);
  const auto mismatched_index = mismatched.function_indices().front();
  const auto mismatched_before = syscall_table.target(mismatched_index);
  expect_format_error(
      [&] {
        static_cast<void>(link_function_imports(
            importer, 0U, LibraryPrivilege::user,
            {{&direct, LibraryPrivilege::kernel, &syscall_table,
              &mismatched}}));
      },
      "syscall allocation bound to a different export target");
  check(get_runtime32(importer, kStub) == 0xaaaaaaa1U &&
            get_runtime32(importer, kStub + 4U) == 0xbbbbbbb2U &&
            syscall_table.target(mismatched_index) == mismatched_before,
        "mismatched syscall allocation partially mutated guest state");

  const auto syscall_report = link_function_imports(
      importer, 0U, LibraryPrivilege::user,
      {{&direct, LibraryPrivilege::kernel, &syscall_table,
        &syscall_allocation}});
  check(syscall_report.status == FunctionLinkStatus::linked &&
            syscall_report.syscall_stubs == 1U &&
            get_runtime32(importer, kStub) == 0x03e00008U &&
            get_runtime32(importer, kStub + 4U) ==
                encode_syscall(syscall_index) &&
            syscall_table.target(syscall_index) == 0x88012344U,
        "syscall function link did not consume guest allocation");

  direct.attributes = 0U;
  importer.imports[0].attributes = psprecomp::baremetal::kLibraryWeakImport;
  put32(importer.segments[0].bytes, 0x20U, 0xaaaaaaa1U);
  put32(importer.segments[0].bytes, 0x24U, 0xbbbbbbb2U);
  const auto weak_report = link_function_imports(
      importer, 0U, LibraryPrivilege::user,
      {{&direct, LibraryPrivilege::kernel, {}}});
  check(weak_report.status == FunctionLinkStatus::weak_unresolved &&
            weak_report.unresolved_stubs == 2U &&
            get_runtime32(importer, kStub) == 0x0000054cU &&
            get_runtime32(importer, kStub + 4U) == 0U,
        "weak unresolved import did not become not-linked syscall stubs");

  direct.attributes = psprecomp::baremetal::kLibraryNoLinkExport;
  put32(importer.segments[0].bytes, 0x20U, 0xaaaaaaa1U);
  put32(importer.segments[0].bytes, 0x24U, 0xbbbbbbb2U);
  const auto no_link_report = link_function_imports(
      importer, 0U, LibraryPrivilege::kernel,
      {{&direct, LibraryPrivilege::kernel, {}}});
  check(no_link_report.status == FunctionLinkStatus::export_cannot_be_linked &&
            get_runtime32(importer, kStub) == 0xaaaaaaa1U &&
            get_runtime32(importer, kStub + 4U) == 0xbbbbbbb2U,
        "NOLINK export was accepted as weak or mutated a fatal import");

  direct.attributes = 0U;
  direct.version = 0x0101U;
  const auto old_report = link_function_imports(
      importer, 0U, LibraryPrivilege::kernel,
      {{&direct, LibraryPrivilege::kernel, {}}});
  check(old_report.status == FunctionLinkStatus::weak_unresolved,
        "older resident did not remain unresolved for weak import");

  importer.imports[0].attributes = 0U;
  direct.version = 0x0103U;
  put32(importer.segments[0].bytes, 0x20U, 0xaaaaaaa1U);
  put32(importer.segments[0].bytes, 0x24U, 0xbbbbbbb2U);
  const auto direct_to_user = link_function_imports(
      importer, 0U, LibraryPrivilege::user,
      {{&direct, LibraryPrivilege::kernel, {}}});
  check(direct_to_user.status ==
            FunctionLinkStatus::kernel_direct_export_to_user &&
            get_runtime32(importer, kStub) == 0xaaaaaaa1U &&
            get_runtime32(importer, kStub + 4U) == 0xbbbbbbb2U,
        "strong kernel-direct to user failure mutated the importer");

  auto syscall = direct;
  syscall.attributes = psprecomp::baremetal::kLibrarySyscallExport;
  const auto syscall_to_kernel = link_function_imports(
      importer, 0U, LibraryPrivilege::kernel,
      {{&syscall, LibraryPrivilege::kernel, &syscall_table,
        &syscall_allocation}});
  check(syscall_to_kernel.status ==
            FunctionLinkStatus::kernel_syscall_export_to_kernel &&
            get_runtime32(importer, kStub) == 0xaaaaaaa1U,
        "strong kernel-syscall to kernel failure mutated the importer");

  const auto user_to_kernel = link_function_imports(
      importer, 0U, LibraryPrivilege::kernel,
      {{&direct, LibraryPrivilege::user, {}}});
  check(user_to_kernel.status == FunctionLinkStatus::user_export_to_kernel &&
            get_runtime32(importer, kStub) == 0xaaaaaaa1U,
        "strong user-export to kernel failure mutated the importer");

  const auto ordered = link_function_imports(
      importer, 0U, LibraryPrivilege::user,
      {{&direct, LibraryPrivilege::kernel, {}},
       {&syscall, LibraryPrivilege::kernel, &syscall_table,
        &syscall_allocation}});
  check(ordered.status == FunctionLinkStatus::linked &&
            ordered.resident_index == std::optional<std::size_t>(1U) &&
            get_runtime32(importer, kStub) == 0x03e00008U &&
            get_runtime32(importer, kStub + 4U) ==
                encode_syscall(syscall_index),
        "ordered resident selection stopped after an incompatible provider");

  auto bucket_head = direct;
  bucket_head.function_addresses = {0x88056780U};
  const auto bucket_order = link_function_imports(
      importer, 0U, LibraryPrivilege::kernel,
      {{&bucket_head, LibraryPrivilege::kernel, {}},
       {&direct, LibraryPrivilege::kernel, {}}});
  check(bucket_order.status == FunctionLinkStatus::linked &&
            bucket_order.resident_index == std::optional<std::size_t>(0U) &&
            get_runtime32(importer, kStub) == encode_direct_jump(0x88056780U),
        "linker did not select newest LoadCore bucket-head resident first");

  put32(importer.segments[0].bytes, 0x20U, 0xaaaaaaa1U);
  expect_format_error(
      [&] {
        static_cast<void>(link_function_imports(
            importer, 0U, LibraryPrivilege::user,
            {{&syscall, LibraryPrivilege::kernel, {}}}));
      },
      "syscall resident without guest indices");
  check(get_runtime32(importer, kStub) == 0xaaaaaaa1U,
        "malformed syscall assignment partially mutated importer");

  const auto original_stubs = importer.imports[0].function_stubs;
  importer.imports[0].function_stubs = kBase + 0x78U;
  expect_format_error(
      [&] {
        static_cast<void>(link_function_imports(
            importer, 0U, LibraryPrivilege::kernel,
            {{&direct, LibraryPrivilege::kernel, {}}}));
      },
      "function stub table crossing importer boundary");
  importer.imports[0].function_stubs = original_stubs;

  LoadedPrx wrapping;
  wrapping.segments.push_back(
      LoadedSegment{0xfffffffcU, std::vector<std::uint8_t>(8U, 0xaaU),
                    0U, 0U, 0U, std::nullopt});
  auto wrapping_import = imports;
  wrapping_import.function_nids = {0x22222222U};
  wrapping_import.function_stubs = 0xfffffffcU;
  wrapping.imports.push_back(wrapping_import);
  const auto before_wrap_rejection = wrapping.segments[0].bytes;
  expect_format_error(
      [&] {
        static_cast<void>(link_function_imports(
            wrapping, 0U, LibraryPrivilege::kernel,
            {{&direct, LibraryPrivilege::kernel, {}}}));
      },
      "function stub whose second word wraps address space");
  check(wrapping.segments[0].bytes == before_wrap_rejection,
        "wrapping stub partially mutated before rejection");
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
  check(loaded.segments.front().file_size == image.segments().front().file_size &&
            loaded.segments.front().flags == image.segments().front().flags &&
            loaded.segments.front().program_header_index ==
                std::optional<std::size_t>(
                    image.segments().front().program_header_index),
        "loaded PT_LOAD lost file/flag/program-header evidence");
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
  check(loaded.segments[0].program_header_index ==
            std::optional<std::size_t>(0U) &&
            loaded.segments[1].program_header_index ==
                std::optional<std::size_t>(2U),
        "loaded segments lost their original program-header indices");
  check(get32(loaded.segments[0].bytes, 0U) == 0x08805020U,
        "relocation did not use original program-header index 2");
}

void test_sectionless_rel2() {
  auto rel2 = rel2_prefix();
  // Select offset segment 0 and establish an inline zero base.
  append16(rel2, 1U);
  append16(rel2, rel2_command(2U, 1U, 1U, 0));
  append16(rel2, rel2_command(2U, 1U, 2U, 4));
  append16(rel2, rel2_command(2U, 1U, 3U, 4));
  append16(rel2, rel2_command(6U, 1U, 4U, 4));
  append16(rel2, 0xfffcU);
  append16(rel2, rel2_command(5U, 1U, 4U, 4));
  append16(rel2, rel2_command(2U, 1U, 5U, 4));
  append16(rel2, rel2_command(2U, 1U, 6U, 4));
  append16(rel2, rel2_command(2U, 1U, 7U, 4));

  auto bytes = make_rel2_prx(rel2);
  put32(bytes, 0x100U, 0x24010001U);
  put32(bytes, 0x104U, 0x20U);
  put32(bytes, 0x108U, 0x08000004U);
  put32(bytes, 0x10cU, 0x3c010000U);
  put32(bytes, 0x110U, 0x3c020001U);
  put32(bytes, 0x114U, 0x2421fffcU);
  put32(bytes, 0x118U, 0x0c000004U);
  put32(bytes, 0x11cU, 0x08000008U);

  const auto image = PrxImage::parse(
      std::move(bytes), RelocationDialect::loadcore);
  check(image.sections().empty(), "sectionless REL2 image invented sections");
  check(image.relocations().empty(), "sectionless REL2 image invented SHT relocations");
  check(image.compressed_relocations().size() == 8U,
        "REL2 relocation inventory mismatch");
  const auto loaded = image.load(0x08804000U);
  const auto& data = loaded.segments.front().bytes;
  check(get32(data, 0U) == 0x24015001U, "REL2 R_MIPS_16 failed");
  check(get32(data, 4U) == 0x08805020U, "REL2 R_MIPS_32 failed");
  check(get32(data, 8U) == 0x0a201404U, "REL2 R_MIPS_26 failed");
  check(get32(data, 12U) == 0x3c010880U, "REL2 explicit-addend HI16 failed");
  check(get32(data, 16U) == 0x3c020881U, "REL2 retained-addend HI16 failed");
  check(get32(data, 20U) == 0x24214ffcU, "REL2 LO16 failed");
  check(get32(data, 24U) == 0x0a201404U, "REL2 forced J26 failed");
  check(get32(data, 28U) == 0x0e201408U, "REL2 forced JAL26 failed");
  check(loaded.imports.empty(), "sectionless image invented import metadata");
}

void test_reboot_rel2_mapping() {
  auto rel2 = reboot_rel2_prefix();
  append16(rel2, 1U);
  append16(rel2, rel2_command(2U, 1U, 1U, 0));
  append16(rel2, rel2_command(2U, 1U, 2U, 4));
  append16(rel2, rel2_command(2U, 1U, 3U, 4));
  append16(rel2, rel2_command(6U, 1U, 4U, 4));
  append16(rel2, 0xfffcU);
  append16(rel2, rel2_command(5U, 1U, 4U, 4));
  append16(rel2, rel2_command(2U, 1U, 5U, 4));
  append16(rel2, rel2_command(2U, 1U, 6U, 4));
  append16(rel2, rel2_command(2U, 1U, 7U, 4));

  auto bytes = make_rel2_prx(rel2);
  put32(bytes, 0x100U, 0x24010001U);
  put32(bytes, 0x104U, 0x20U);
  // Raw reboot type 1 must preserve this JAL opcode; mapping it to forced-J
  // would otherwise produce the same result as a J input.
  put32(bytes, 0x108U, 0x0c000004U);
  put32(bytes, 0x10cU, 0x3c010000U);
  put32(bytes, 0x110U, 0x3c020001U);
  put32(bytes, 0x114U, 0x2421fffcU);
  put32(bytes, 0x118U, 0x0c000004U);
  put32(bytes, 0x11cU, 0x08000008U);

  const auto image = PrxImage::parse(
      std::move(bytes), RelocationDialect::reboot);
  check(image.compressed_relocations().size() == 8U,
        "reboot REL2 relocation inventory mismatch");
  const auto loaded = image.load(0x08804000U);
  const auto& data = loaded.segments.front().bytes;
  check(get32(data, 0U) == 0x24015001U &&
            get32(data, 4U) == 0x08805020U &&
            get32(data, 8U) == 0x0e201404U &&
            get32(data, 12U) == 0x3c010880U &&
            get32(data, 16U) == 0x3c020881U &&
            get32(data, 20U) == 0x24214ffcU &&
            get32(data, 24U) == 0x0a201404U &&
            get32(data, 28U) == 0x0e201408U,
        "reboot REL2 type remapping diverged");
}

void test_sectionless_module_info_inventory() {
  constexpr std::uint32_t kBase = 0x08804000U;
  const auto loaded = PrxImage::parse(
                          make_module_info_rel2_prx(),
                          RelocationDialect::loadcore)
                          .load(kBase);
  check(loaded.module_info.has_value(),
        "sectionless p_paddr did not discover SceModuleInfo");
  check(loaded.module_info->runtime_address == kBase &&
            loaded.module_info->attributes == 0x1007U &&
            loaded.module_info->version == 0x0108U &&
            loaded.module_info->name == "synthetic_module" &&
            loaded.module_info->global_pointer == kBase + 0x200U &&
            loaded.module_info->export_top == kBase + 0x40U &&
            loaded.module_info->import_top == kBase + 0x80U,
        "SceModuleInfo metadata mismatch");
  check(loaded.exports.size() == 2U,
        "sectionless export inventory count mismatch");
  check(!loaded.exports[0].name.has_value() &&
            loaded.exports[0].function_nids ==
                std::vector<std::uint32_t>{0x11111111U} &&
            loaded.exports[0].variable_nids ==
                std::vector<std::uint32_t>{0x22222222U} &&
            loaded.exports[0].function_addresses ==
                std::vector<std::uint32_t>{kBase + 0x220U} &&
            loaded.exports[0].variable_addresses ==
                std::vector<std::uint32_t>{kBase + 0x224U},
        "anonymous export inventory mismatch");
  check(loaded.exports[1].name ==
            std::optional<std::string>("SyntheticExport") &&
            loaded.exports[1].function_nids ==
                std::vector<std::uint32_t>{0x33333333U} &&
            loaded.exports[1].variable_nids ==
                std::vector<std::uint32_t>{0x66666666U} &&
            loaded.exports[1].function_addresses ==
                std::vector<std::uint32_t>{kBase + 0x228U} &&
            loaded.exports[1].variable_addresses ==
                std::vector<std::uint32_t>{kBase + 0x22cU},
        "named len-5 export inventory mismatch");
  check(loaded.imports.size() == 1U &&
            loaded.imports[0].name == "SyntheticImport" &&
            loaded.imports[0].runtime_address ==
                loaded.module_info->import_top &&
            loaded.imports[0].function_nids ==
                std::vector<std::uint32_t>{0x44444444U} &&
            loaded.imports[0].variable_nids ==
                std::vector<std::uint32_t>{0x55555555U} &&
            loaded.imports[0].variable_relocation_addresses ==
                std::vector<std::uint32_t>{kBase + 0x230U} &&
            loaded.imports[0].function_stubs == kBase + 0x1b0U &&
            loaded.imports[0].variable_stubs == kBase + 0x1c0U,
        "sectionless import inventory mismatch");

  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 48U, kBase + 0x9cU);
    bytes[0x100U + 0x88U] = 7U;
    put32(bytes, 0x100U + 0x98U, 0xabcd0002U);
    put32(bytes, 0x100U + 0x1c8U, kBase + 0x234U);
    put32(bytes, 0x100U + 0x1ccU, 0x77777777U);
    const auto extended = PrxImage::parse(
                              bytes, RelocationDialect::loadcore)
                              .load(kBase);
    check(extended.imports[0].entry_length_words == 7U &&
              extended.imports[0].variable_stub_count == 1U &&
              extended.imports[0].alternate_variable_count_word ==
                  0xabcd0002U &&
              extended.imports[0].variable_nids ==
                  std::vector<std::uint32_t>{0x55555555U, 0x77777777U},
          "len-7 import did not use the low-half alternate maximum");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 48U, kBase + 0x9cU);
    bytes[0x100U + 0x88U] = 7U;
    bytes[0x100U + 0x89U] = 2U;
    put32(bytes, 0x100U + 0x98U, 0x12340001U);
    put32(bytes, 0x100U + 0x1c8U, kBase + 0x234U);
    put32(bytes, 0x100U + 0x1ccU, 0x77777777U);
    const auto extended = PrxImage::parse(
                              bytes, RelocationDialect::loadcore)
                              .load(kBase);
    check(extended.imports[0].variable_stub_count == 2U &&
              extended.imports[0].alternate_variable_count_word ==
                  0x12340001U &&
              extended.imports[0].variable_nids.size() == 2U,
          "len-7 import stopped preferring the larger raw byte count");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 48U, kBase + 0xa0U);
    bytes[0x100U + 0x88U] = 8U;
    put32(bytes, 0x100U + 0x98U, 2U);
    put32(bytes, 0x100U + 0x9cU, 0xfeedfaceU);
    put32(bytes, 0x100U + 0x1c8U, kBase + 0x234U);
    put32(bytes, 0x100U + 0x1ccU, 0x77777777U);
    const auto extended = PrxImage::parse(
                              bytes, RelocationDialect::loadcore)
                              .load(kBase);
    check(extended.imports[0].entry_length_words == 8U &&
              extended.imports[0].variable_nids.size() == 2U,
          "len-8 import did not use the len>=7 variable-count path");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 48U, kBase + 0x94U);
    bytes[0x100U + 0x88U] = 5U;
    bytes[0x100U + 0x89U] = 7U;
    const auto short_record = PrxImage::parse(
                                  bytes, RelocationDialect::loadcore)
                                  .load(kBase);
    check(short_record.imports[0].entry_length_words == 5U &&
              short_record.imports[0].variable_stub_count == 7U &&
              short_record.imports[0].variable_nids.empty(),
          "len-5 import did not ignore its raw variable-count byte");
  }

  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 64U, 0x800003e0U);
    expect_format_error(
        [&bytes] {
          static_cast<void>(PrxImage::parse(
              bytes, RelocationDialect::loadcore));
        },
        "SceModuleInfo outside first PT_LOAD file payload");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 40U, kBase + 0x61U);
    expect_format_error(
        [&bytes] {
          static_cast<void>(PrxImage::parse(
                                bytes, RelocationDialect::loadcore)
                                .load(kBase));
        },
        "export record coverage");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 0x50U, kBase + 0x2f0U);
    std::fill_n(bytes.begin() + 0x100U + 0x2f0U, 16U, 'x');
    expect_format_error(
        [&bytes] {
          static_cast<void>(PrxImage::parse(
                                bytes, RelocationDialect::loadcore)
                                .load(kBase));
        },
        "unterminated export name");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    constexpr std::uint32_t kExternalExport = 0x04000000U;
    constexpr std::uint32_t kExternalVariableRelocations = 0x08400000U;
    put32(bytes, 0x100U + 0x108U, kExternalExport);
    put32(bytes, 0x100U + 0x1c0U, kExternalVariableRelocations);
    const auto external = PrxImage::parse(
                              bytes, RelocationDialect::loadcore)
                              .load(kBase);
    check(external.exports[0].function_addresses ==
              std::vector<std::uint32_t>{kExternalExport} &&
              external.imports[0].variable_relocation_addresses ==
                  std::vector<std::uint32_t>{
                      kExternalVariableRelocations},
          "inventory imposed same-module ownership on guest target values");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    bytes[0x100U + 0x48U] = 0U;
    expect_format_error(
        [&bytes] {
          static_cast<void>(PrxImage::parse(
                                bytes, RelocationDialect::loadcore)
                                .load(kBase));
        },
        "zero-length export record");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 0x4cU, 0xfffffff8U);
    expect_format_error(
        [&bytes] {
          static_cast<void>(PrxImage::parse(
                                bytes, RelocationDialect::loadcore)
                                .load(kBase));
        },
        "unmapped export entry table");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 44U, kBase + 0x98U);
    put32(bytes, 0x100U + 48U, kBase + 0x80U);
    expect_format_error(
        [&bytes] {
          static_cast<void>(PrxImage::parse(
                                bytes, RelocationDialect::loadcore)
                                .load(kBase));
        },
        "reversed import range");
  }
  {
    auto bytes = make_module_info_rel2_prx();
    put32(bytes, 0x100U + 44U, 0U);
    put32(bytes, 0x100U + 48U, 0U);
    expect_format_error(
        [&bytes] {
          static_cast<void>(PrxImage::parse(
                                bytes, RelocationDialect::loadcore)
                                .load(kBase));
        },
        "unmapped empty import range endpoint");
  }
}

void test_rel2_signed_offsets_and_unaligned_destination() {
  {
    auto bytes = make_rel2_prx(rel2_prefix());
    put32(bytes, 24U, 0xffffffffU);
    const auto loaded =
        PrxImage::parse(std::move(bytes), RelocationDialect::loadcore)
            .load(0x88000000U);
    check(loaded.entry == 0xffffffffU,
          "sectionless firmware no-entry sentinel was relocated");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, static_cast<std::uint16_t>(1U | (8U << 4U)));
    append16(rel2, rel2_command(2U, 1U, 2U, -4));
    auto bytes = make_rel2_prx(rel2);
    put32(bytes, 0x104U, 0x20U);
    const auto loaded =
        PrxImage::parse(std::move(bytes), RelocationDialect::loadcore)
            .load(0x08804000U);
    check(get32(loaded.segments[0].bytes, 4U) == 0x08805020U,
          "REL2 signed short negative delta failed");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, static_cast<std::uint16_t>(1U | (8U << 4U)));
    append16(rel2, rel2_command(3U, 1U, 2U, -1));
    append16(rel2, 0xfffcU);
    auto bytes = make_rel2_prx(rel2);
    put32(bytes, 0x104U, 0x20U);
    const auto loaded =
        PrxImage::parse(std::move(bytes), RelocationDialect::loadcore)
            .load(0x08804000U);
    check(get32(loaded.segments[0].bytes, 4U) == 0x08805020U,
          "REL2 signed long negative delta failed");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, rel2_command(4U, 1U, 2U, 0));
    append32(rel2, 1U);
    auto bytes = make_rel2_prx(rel2);
    put32(bytes, 0x101U, 0x20U);
    const auto loaded =
        PrxImage::parse(std::move(bytes), RelocationDialect::loadcore)
            .load(0x08804000U);
    check(get32(loaded.segments[0].bytes, 1U) == 0x08805020U,
          "REL2 unaligned destination failed");
  }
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
    auto bytes = make_prx({{0x7eU, 2U}});
    expect_format_error([&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
                        "relocation segment bounds");
  }
  {
    // sh_info is not a destination bound: a word of the segment outside the
    // named allocated section still relocates.
    const auto image = PrxImage::parse(make_prx({{0x50U, 2U}}));
    check(get32(image.load(0x08804000U).segments.front().bytes, 0x50U) == 0x08804000U,
          "segment-bound relocation outside its named section was not applied");
  }
  {
    // A relocation section for unallocated (debug) data never touches segments.
    auto bytes = make_prx({{0U, 2U}});
    put32(bytes, 0x200U + 80U + 28U, 3U);
    const auto image = PrxImage::parse(std::move(bytes));
    check(image.relocations().empty() &&
              get32(image.load(0x08804000U).segments.front().bytes, 0U) == 0U,
          "relocations of an unallocated section reached a loaded segment");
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
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    const auto bytes = make_rel2_prx(rel2);
    expect_format_error(
        [&bytes] { static_cast<void>(PrxImage::parse(bytes)); },
        "REL2 without an explicit dialect");
    expect_format_error(
        [&bytes] {
          static_cast<void>(PrxImage::parse(
              bytes, static_cast<RelocationDialect>(0xffU)));
        },
        "REL2 with an invalid explicit dialect");
  }
  {
    auto bytes = make_rel2_prx(rel2_prefix());
    put32(bytes, 32U, 1U);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "noncanonical absent section table");
  }
  {
    auto rel2 = rel2_prefix();
    rel2[0] = 1U;
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 reserved header");
  }
  {
    auto rel2 = rel2_prefix();
    rel2[2] = 0U;
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 zero flag width");
  }
  {
    auto rel2 = rel2_prefix();
    rel2[4] = 1U;
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 flag table size");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 0U);
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 strict flag-table index-zero policy");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, rel2_command(2U, 0U, 0U, 0));
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 strict type-table index-zero policy");
  }
  {
    auto rel2 = rel2_prefix();
    rel2[13] = 8U;
    append16(rel2, 1U);
    append16(rel2, rel2_command(2U, 0U, 1U, 0));
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 unsupported relocation type");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, rel2_command(2U, 1U, 1U, 0));
    auto bytes = make_rel2_prx(rel2);
    put32(bytes, 84U, 4U);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "non-PT_LOAD program header before REL2");
  }
  {
    auto bytes = make_rel2_prx(rel2_prefix());
    put16(bytes, 44U, 6U);
    std::copy_n(bytes.begin() + 116, 32U, bytes.begin() + 212);
    for (std::size_t index = 2U; index < 5U; ++index) {
      const std::size_t at = 52U + index * 32U;
      put32(bytes, at, 1U);
      put32(bytes, at + 4U, 0U);
      put32(bytes, at + 8U, 0U);
      put32(bytes, at + 12U, 0U);
      put32(bytes, at + 16U, 0U);
      put32(bytes, at + 20U, 0U);
      put32(bytes, at + 24U, 6U);
      put32(bytes, at + 28U, 1U);
    }
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 more than four PT_LOAD segments");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, 0x003aU);
    auto bytes = make_rel2_prx(rel2);
    put16(bytes, 44U, 4U);
    std::copy_n(bytes.begin() + 116, 32U, bytes.begin() + 148);
    put32(bytes, 116U, 1U);
    put32(bytes, 120U, 0x160U);
    put32(bytes, 124U, 0x2000U);
    put32(bytes, 128U, 0U);
    put32(bytes, 132U, 0x10U);
    put32(bytes, 136U, 0x10U);
    put32(bytes, 140U, 6U);
    put32(bytes, 144U, 0x10U);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 segment index");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, rel2_command(4U, 0U, 2U, 0));
    append32(rel2, 0x40U);
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 destination bounds");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, rel2_command(4U, 0U, 2U, 0));
    append32(rel2, 0x20U);
    auto bytes = make_rel2_prx(rel2);
    put32(bytes, 68U, 0x20U);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "REL2 destination in zero-fill-only extent");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, rel2_command(2U, 1U, 3U, 0));
    const auto image = PrxImage::parse(
        make_rel2_prx(rel2), RelocationDialect::loadcore);
    expect_format_error([&image] { static_cast<void>(image.load(0x08804001U)); },
                        "REL2 unaligned jump base");
  }
  {
    auto rel2 = rel2_prefix();
    rel2.push_back(1U);
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "truncated REL2 command");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, rel2_command(3U, 0U, 2U, 0));
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "truncated REL2 long delta");
  }
  {
    auto rel2 = rel2_prefix();
    append16(rel2, 1U);
    append16(rel2, rel2_command(6U, 0U, 4U, 0));
    auto bytes = make_rel2_prx(rel2);
    expect_format_error([&bytes] {
      static_cast<void>(PrxImage::parse(bytes, RelocationDialect::loadcore));
    },
                        "truncated REL2 addend");
  }
}

}  // namespace

int main() {
  try {
    test_icache_fixture();
#ifdef PSP_FIRMWARE_REBOOT_01G
    test_reboot_boot_random_oracle();
#endif
#ifdef PSP_FIRMWARE_THREADMAN
    test_threadman_rel2_oracle();
#endif
#ifdef PSP_FIRMWARE_FLASH0
    test_reboot_rel2_firmware_oracles();
    test_real_firmware_function_link();
    test_firmware_rel2_corpus();
#endif
    test_guest_syscall_table();
    test_live_count_registry();
    test_resident_registry();
    test_resident_client_lifecycle();
    test_resident_cache_updates();
    test_variable_relocations();
    test_variable_client_lifecycle();
    test_function_linker();
    test_relocations();
    test_relocation_program_header_indices();
    test_sectionless_rel2();
    test_reboot_rel2_mapping();
    test_sectionless_module_info_inventory();
    test_rel2_signed_offsets_and_unaligned_destination();
    test_cpu_corpus_loads();
    test_negative_mutations();
    std::cout << "PRX loader tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
