#include "machine_memory.hpp"

#include "scheduler.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <string>
#include <utility>
#include <vector>

namespace psprecomp::memory {
namespace {

struct CacheLine final {
  explicit CacheLine(const std::size_t line_size) : bytes(line_size, 0U) {}

  std::vector<std::uint8_t> bytes;
  std::uint32_t tag{};
  std::uint64_t age{};
  bool valid{};
  bool dirty{};
};

struct FunctionalCache final {
  explicit FunctionalCache(const CacheGeometry& cache_geometry)
      : geometry(cache_geometry), set_generations(geometry.set_count, 1U) {
    sets.reserve(geometry.set_count);
    for (std::size_t set = 0; set < geometry.set_count; ++set) {
      std::vector<CacheLine> lines;
      lines.reserve(geometry.way_count);
      for (std::size_t way = 0; way < geometry.way_count; ++way) {
        lines.emplace_back(geometry.line_size);
      }
      sets.push_back(std::move(lines));
    }
  }

  CacheGeometry geometry;
  std::vector<std::vector<CacheLine>> sets;
  std::vector<std::uint64_t> set_generations;
  std::uint64_t clock{};
};

struct CpuCaches final {
  explicit CpuCaches(const CacheGeometry& geometry)
      : data(geometry), instruction(geometry) {}

  FunctionalCache data;
  FunctionalCache instruction;
};

bool multiply_overflows(const std::size_t left,
                        const std::size_t right) noexcept {
  return right != 0U &&
         left > std::numeric_limits<std::size_t>::max() / right;
}

void validate_geometry(const CacheGeometry& geometry,
                       const std::size_t ram_size) {
  constexpr std::size_t kMaximumCacheLines = 4096U;
  if (geometry.line_size < 4U ||
      (geometry.line_size & (geometry.line_size - 1U)) != 0U ||
      geometry.set_count == 0U || geometry.way_count == 0U) {
    throw std::invalid_argument(
        "cache geometry requires a power-of-two line and nonzero sets/ways");
  }
  if (geometry.line_size > ram_size ||
      ram_size % geometry.line_size != 0U ||
      kMainRamPhysicalBase % geometry.line_size != 0U ||
      geometry.line_size > kVramSizeBytes ||
      kVramSizeBytes % geometry.line_size != 0U ||
      kVramPhysicalBase % geometry.line_size != 0U ||
      multiply_overflows(geometry.set_count, geometry.way_count)) {
    throw std::invalid_argument(
        "cache geometry is incompatible with implemented physical memory");
  }
  const auto line_count = geometry.set_count * geometry.way_count;
  if (multiply_overflows(line_count, geometry.line_size) ||
      line_count > kMaximumCacheLines ||
      line_count * geometry.line_size > ram_size) {
    throw std::invalid_argument("cache capacity exceeds locked main RAM");
  }
}

machine::PrivilegeMode machine_privilege(const cpu::CpuState& state) {
  const auto privilege = state.effective_privilege();
  if (!privilege.has_value()) {
    throw std::invalid_argument(
        "CPU Status.KSU has an unsupported privilege encoding");
  }
  return *privilege == cpu::PrivilegeMode::Kernel
             ? machine::PrivilegeMode::Kernel
             : machine::PrivilegeMode::User;
}

constexpr std::uint64_t kDispatchTokenMagic =
    UINT64_C(0x5053504449535031);
constexpr std::uint64_t kCachedStoreLeaseMagic =
    UINT64_C(0x5053504c45415331);
constexpr std::uint64_t kCachedLoadLeaseMagic =
    UINT64_C(0x5053504c4f414431);
constexpr std::uint64_t kCapturedFetchTicketMagic =
    UINT64_C(0x5053504645544331);

constexpr std::uint64_t next_set_generation_value(
    const std::uint64_t generation) noexcept {
  return generation == 0U ||
                 generation >=
                     std::numeric_limits<std::uint64_t>::max() - 1U
             ? 0U
             : generation + 1U;
}

constexpr bool dispatch_epoch_available(
    const std::uint64_t epoch) noexcept {
  return epoch < std::numeric_limits<std::uint64_t>::max() - 1U;
}

constexpr bool clock_can_advance(const std::uint64_t clock,
                                 const std::uint32_t count) noexcept {
  return count != 0U &&
         clock <= std::numeric_limits<std::uint64_t>::max() - count;
}

static_assert(next_set_generation_value(1U) == 2U &&
                  next_set_generation_value(
                      std::numeric_limits<std::uint64_t>::max() - 1U) == 0U &&
                  next_set_generation_value(
                      std::numeric_limits<std::uint64_t>::max()) == 0U &&
                  next_set_generation_value(0U) == 0U,
              "cache identity generations must poison instead of wrapping");
static_assert(dispatch_epoch_available(1U) &&
                  !dispatch_epoch_available(
                      std::numeric_limits<std::uint64_t>::max() - 1U) &&
                  clock_can_advance(
                      std::numeric_limits<std::uint64_t>::max() - 4U, 4U) &&
                  !clock_can_advance(
                      std::numeric_limits<std::uint64_t>::max() - 3U, 4U),
              "compiled dispatch must deopt at deterministic exhaustion");

std::uint64_t pointer_word(const void* pointer) noexcept {
  return static_cast<std::uint64_t>(
      reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint64_t privilege_word(const cpu::PrivilegeMode privilege) noexcept {
  return static_cast<std::uint64_t>(privilege);
}

void append_u8(std::vector<std::uint8_t>& output,
               const std::uint8_t value) {
  output.push_back(value);
}

void append_u32(std::vector<std::uint8_t>& output,
                std::uint32_t value) {
  for (unsigned int byte = 0U; byte < 4U; ++byte) {
    output.push_back(static_cast<std::uint8_t>(value));
    value >>= 8U;
  }
}

void append_u64(std::vector<std::uint8_t>& output,
                std::uint64_t value) {
  for (unsigned int byte = 0U; byte < 8U; ++byte) {
    output.push_back(static_cast<std::uint8_t>(value));
    value >>= 8U;
  }
}

void append_string(std::vector<std::uint8_t>& output, const std::string& value) {
  if (value.size() > UINT32_MAX) {
    throw std::logic_error("checkpoint string is too large");
  }
  append_u32(output, static_cast<std::uint32_t>(value.size()));
  output.insert(output.end(), value.begin(), value.end());
}

crypto::Sha256Digest domain_digest(const char* domain,
                                   const std::vector<std::uint8_t>& bytes) {
  crypto::Sha256 digest;
  const auto length = std::char_traits<char>::length(domain);
  digest.update(reinterpret_cast<const std::uint8_t*>(domain), length);
  const std::uint8_t separator = 0U;
  digest.update(&separator, 1U);
  digest.update(bytes);
  return digest.finish();
}

std::vector<std::uint8_t> serialize_cache(const FunctionalCache& cache) {
  std::vector<std::uint8_t> output;
  const auto line_count = cache.geometry.set_count * cache.geometry.way_count;
  output.reserve(48U + cache.geometry.set_count * 8U +
                 line_count * (24U + cache.geometry.line_size));
  append_u32(output, 1U);
  append_u64(output, cache.geometry.line_size);
  append_u64(output, cache.geometry.set_count);
  append_u64(output, cache.geometry.way_count);
  append_u64(output, cache.clock);
  append_u64(output, cache.set_generations.size());
  for (const auto generation : cache.set_generations) {
    append_u64(output, generation);
  }
  append_u64(output, cache.sets.size());
  for (std::size_t set_index = 0U; set_index < cache.sets.size(); ++set_index) {
    const auto& set = cache.sets[set_index];
    append_u64(output, set_index);
    append_u64(output, set.size());
    for (std::size_t way_index = 0U; way_index < set.size(); ++way_index) {
      const auto& line = set[way_index];
      append_u64(output, way_index);
      append_u32(output, line.tag);
      append_u64(output, line.age);
      append_u8(output, line.valid ? 1U : 0U);
      append_u8(output, line.dirty ? 1U : 0U);
      append_u64(output, line.bytes.size());
      output.insert(output.end(), line.bytes.begin(), line.bytes.end());
    }
  }
  return output;
}

}  // namespace

struct MachineMemory::Impl final {
  enum class RetainedLeaseKind : std::uint8_t { None, Store, Load };
  enum class PostIplWindowRangeStatus : std::uint8_t {
    Outside,
    Accepted,
    Rejected,
  };

  struct PostIplBootDataWindowState final {
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint8_t> valid;
    std::string profile_identity;
    std::string evidence_identity;
    crypto::Sha256Digest initial_bytes_digest;
    std::uint32_t initial_size{};
    std::optional<PostIplBootDataScratchRangeConfig> writable_scratch;
  };

  Impl(const machine::MachineProfile& profile,
       const CacheProfile& cache_profile, std::unique_ptr<MmioDevice> devices,
       std::optional<PostIplBootDataWindowConfig> boot_data_window_config)
      : map(profile),
        machine_profile_digest(
            profile.identity().machine_profile_digest.bytes()),
        boot_rom_size_bytes(profile.boot_rom_size_bytes()),
        ram(profile.identity().ram_size_bytes, 0U),
        vram(kVramSizeBytes, 0U),
        main(cache_profile.main_cpu),
        media_engine_geometry_pinned(
            cache_profile.media_engine_geometry_pinned),
        main_index_writeback_invalidate_policy(
            cache_profile.main_index_writeback_invalidate_policy),
        main_create_dirty_policy(cache_profile.main_create_dirty_policy),
        main_data_writeback(cache_profile.main_data_writeback),
        main_data_writeback_invalidate(
            cache_profile.main_data_writeback_invalidate),
        main_instruction_index_policy(
            cache_profile.main_instruction_index_policy),
        main_instruction_lru_invalidate_policy(
            cache_profile.main_instruction_lru_invalidate_policy),
        main_instruction_hit_invalidate_policy(
            cache_profile.main_instruction_hit_invalidate_policy),
        mmio(std::move(devices)),
        post_ipl_boot_data_window(
            boot_data_window_config.has_value()
                ? std::optional<PostIplBootDataWindowState>(
                      make_post_ipl_boot_data_window(
                          profile, std::move(*boot_data_window_config)))
                : std::nullopt) {
    if (media_engine_geometry_pinned) {
      media_engine =
          std::make_unique<CpuCaches>(cache_profile.media_engine);
    }
  }

  static PostIplBootDataWindowState make_post_ipl_boot_data_window(
      const machine::MachineProfile& profile,
      PostIplBootDataWindowConfig config) {
    if (config.initial_bytes.size() <
        kPostIplBootDataWindowMinimumReachedExtent) {
      throw std::invalid_argument(
          "post-IPL boot data window must cover the reached seed/scratch extent");
    }
    if (config.initial_bytes.size() > kPostIplBootDataWindowMaximumExtent) {
      throw std::invalid_argument(
          "post-IPL boot data window exceeds the bounded profile extent");
    }
    if (config.initial_bytes.size() > profile.boot_rom_size_bytes()) {
      throw std::invalid_argument(
          "post-IPL boot data window exceeds the locked BootRom profile extent");
    }
    if (config.profile_identity.empty() || config.evidence_identity.empty()) {
      throw std::invalid_argument(
          "post-IPL boot data window requires explicit profile and evidence identity");
    }
    const auto initial_size = config.initial_bytes.size();
    std::size_t backing_size = initial_size;
    if (config.writable_scratch.has_value()) {
      const auto& scratch = *config.writable_scratch;
      const auto scratch_end = static_cast<std::uint64_t>(scratch.offset) +
          static_cast<std::uint64_t>(scratch.size);
      if (scratch.offset != kPostIplMemlmdA00ScratchOffset ||
          scratch.size != kPostIplMemlmdA00ScratchSize) {
        throw std::invalid_argument(
            "post-IPL writable scratch range is limited to memlmd hwbuff_A00");
      }
      if (scratch.profile_identity.empty() || scratch.evidence_identity.empty()) {
        throw std::invalid_argument(
            "post-IPL writable scratch range requires explicit profile and evidence identity");
      }
      if (scratch.offset < initial_size ||
          scratch_end > kPostIplBootDataWindowMaximumExtent ||
          scratch_end > profile.boot_rom_size_bytes()) {
        throw std::invalid_argument(
            "post-IPL writable scratch range exceeds the bounded BootRom profile extent");
      }
      backing_size = static_cast<std::size_t>(scratch_end);
    }
    std::vector<std::uint8_t> valid(backing_size, 0U);
    std::fill(valid.begin(), valid.begin() +
                                  static_cast<std::ptrdiff_t>(initial_size),
              1U);
    config.initial_bytes.resize(backing_size, 0U);
    const auto initial_digest = crypto::sha256(
        std::vector<std::uint8_t>(
            config.initial_bytes.begin(),
            config.initial_bytes.begin() +
                static_cast<std::ptrdiff_t>(initial_size)));
    return {std::move(config.initial_bytes), std::move(valid),
            std::move(config.profile_identity),
            std::move(config.evidence_identity), initial_digest,
            static_cast<std::uint32_t>(initial_size),
            std::move(config.writable_scratch)};
  }

  machine::AddressMap map;
  std::array<std::uint8_t, 32> machine_profile_digest;
  std::uint32_t boot_rom_size_bytes{};
  std::vector<std::uint8_t> ram;
  std::vector<std::uint8_t> vram;
  CpuCaches main;
  std::unique_ptr<CpuCaches> media_engine;
  bool media_engine_geometry_pinned{};
  CacheIndexWritebackInvalidatePolicy main_index_writeback_invalidate_policy{
      CacheIndexWritebackInvalidatePolicy::Unsupported};
  CacheCreateDirtyPolicy main_create_dirty_policy{
      CacheCreateDirtyPolicy::Unsupported};
  CacheDataWritebackPolicy main_data_writeback{
      CacheDataWritebackPolicy::Unsupported};
  CacheDataWritebackInvalidatePolicy main_data_writeback_invalidate{
      CacheDataWritebackInvalidatePolicy::Unsupported};
  CacheInstructionIndexPolicy main_instruction_index_policy{
      CacheInstructionIndexPolicy::Unsupported};
  CacheInstructionLruInvalidatePolicy main_instruction_lru_invalidate_policy{
      CacheInstructionLruInvalidatePolicy::Unsupported};
  CacheInstructionHitInvalidatePolicy main_instruction_hit_invalidate_policy{
      CacheInstructionHitInvalidatePolicy::Unsupported};
  std::unique_ptr<MmioDevice> mmio;
  std::optional<PostIplBootDataWindowState> post_ipl_boot_data_window;
  struct InstalledRange final {
    std::uint32_t physical_address{};
    std::uint32_t size{};
  };
  std::vector<InstalledRange> installed_ranges;
  std::vector<PostSealModuleRecord> post_seal_modules;
  std::uint64_t next_post_seal_instance{1U};
  std::uint64_t post_seal_epoch{};
  bool cache_callback_faulted{};
  std::uint64_t admission_epoch{1U};
  bool admission_epoch_exhausted{};
  const void* installation_owner{};
  bool installation_sealed{};
  bool runtime_accessed{};
  const void* dispatch_owner{};
  std::uint64_t dispatch_epoch{};
  std::uint64_t active_invocation_generation{};
  std::uint64_t active_dispatch_epoch{};
  cpu::CoreId dispatch_core{cpu::CoreId::Main};
  cpu::PrivilegeMode dispatch_privilege{cpu::PrivilegeMode::Kernel};
  std::uint64_t next_lease_nonce{};
  std::array<std::uint64_t, 16> outstanding_lease{};
  std::array<std::uint64_t, 16> retained_lease{};
  bool lease_outstanding{};
  bool lease_retained{};
  RetainedLeaseKind retained_lease_kind{RetainedLeaseKind::None};
  std::uint64_t next_fetch_nonce{};
  std::array<std::uint64_t, 16> captured_fetch{};
  cpu::CpuState captured_fetch_state{cpu::CoreId::Main};
  std::uint32_t captured_fetch_address{};
  cpu::CapturedFetchOutcome captured_fetch_outcome{};
  bool captured_fetch_pending{};
  bool capturing_fetch{};

  void revoke_lease() noexcept {
    lease_outstanding = false;
    lease_retained = false;
    retained_lease_kind = RetainedLeaseKind::None;
    outstanding_lease.fill(0U);
    retained_lease.fill(0U);
  }

  void advance_admission_epoch() noexcept {
    if (admission_epoch == std::numeric_limits<std::uint64_t>::max()) {
      admission_epoch_exhausted = true;
      return;
    }
    ++admission_epoch;
  }

  void revoke_captured_fetch() noexcept {
    advance_admission_epoch();
    captured_fetch_pending = false;
    captured_fetch.fill(0U);
    captured_fetch_state = cpu::CpuState(cpu::CoreId::Main);
    captured_fetch_address = 0U;
    captured_fetch_outcome = {};
  }

  void revoke_dispatch() noexcept {
    advance_admission_epoch();
    dispatch_owner = nullptr;
    active_invocation_generation = 0U;
    active_dispatch_epoch = 0U;
    revoke_lease();
    revoke_captured_fetch();
  }

  static void bump_set_generation(FunctionalCache& cache,
                                  const std::size_t set_index) noexcept {
    auto& generation = cache.set_generations[set_index];
    generation = next_set_generation_value(generation);
  }

  bool begin_runtime_access(const std::uint32_t address,
                            cpu::MemoryFault& fault) {
    advance_admission_epoch();
    if (installation_owner != nullptr && !installation_sealed) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "runtime access precedes LoadCore installation seal"};
      return false;
    }
    runtime_accessed = true;
    return true;
  }

  CpuCaches& caches(const cpu::CoreId core) noexcept {
    return core == cpu::CoreId::Main ? main : *media_engine;
  }

  bool core_supported(const cpu::CpuState& state,
                      const std::uint32_t address,
                      cpu::MemoryFault& fault) const {
    if (state.core != cpu::CoreId::Main &&
        state.core != cpu::CoreId::MediaEngine) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "memory access names an unknown CPU core"};
      return false;
    }
    if (state.core == cpu::CoreId::MediaEngine &&
        !media_engine_geometry_pinned) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "ME memory access requires an explicitly pinned cache profile"};
      return false;
    }
    return true;
  }

  static bool supported_vram_view(
      const machine::VramView view) noexcept {
    return view == machine::VramView::LinearPrimary ||
           view == machine::VramView::LinearMirror2;
  }

  static std::uint32_t canonical_address(
      const machine::AddressTranslation& translation) noexcept {
    if (translation.vram_view == machine::VramView::LinearMirror2) {
      return translation.physical_address -
             (kVramLinearMirrorPhysicalBase - kVramPhysicalBase);
    }
    return translation.physical_address;
  }

  bool implemented_translation(
      const machine::AddressTranslation& translation) const noexcept {
    return translation.region == machine::PhysicalRegion::MainRam ||
           (translation.region == machine::PhysicalRegion::Vram &&
            supported_vram_view(translation.vram_view));
  }

  PostIplWindowRangeStatus post_ipl_physical_range(
      const std::uint32_t address, const std::uint32_t size,
      std::uint32_t& offset, cpu::MemoryFault& fault) const {
    constexpr std::uint32_t kPhysicalAddressMask = 0x1fffffffU;
    const auto begin = static_cast<std::uint64_t>(address);
    const auto end = begin + size;
    if (size == 0U || address > kPhysicalAddressMask || end < begin ||
        end > static_cast<std::uint64_t>(kPhysicalAddressMask) + 1U) {
      return PostIplWindowRangeStatus::Outside;
    }
    const auto window_begin =
        static_cast<std::uint64_t>(kPostIplBootDataWindowPhysicalBase);
    const auto profile_window_end = window_begin + boot_rom_size_bytes;
    if (end <= window_begin || begin >= profile_window_end) {
      return PostIplWindowRangeStatus::Outside;
    }
    if (begin < window_begin || end > profile_window_end) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "post-IPL boot data window access crosses the BootRom profile extent"};
      return PostIplWindowRangeStatus::Rejected;
    }
    if (!post_ipl_boot_data_window.has_value()) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "post-IPL boot data window is not configured"};
      return PostIplWindowRangeStatus::Rejected;
    }
    const auto window_offset = begin - window_begin;
    const auto window_end_offset = end - window_begin;
    const auto initial_end =
        static_cast<std::uint64_t>(post_ipl_boot_data_window->initial_size);
    const bool in_initial = window_end_offset <= initial_end;
    bool in_scratch = false;
    if (post_ipl_boot_data_window->writable_scratch.has_value()) {
      const auto& scratch = *post_ipl_boot_data_window->writable_scratch;
      const auto scratch_begin = static_cast<std::uint64_t>(scratch.offset);
      const auto scratch_end = scratch_begin + scratch.size;
      in_scratch = window_offset >= scratch_begin &&
          window_end_offset <= scratch_end;
    }
    if (!in_initial && !in_scratch) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "post-IPL boot data window access is outside configured initial data and writable scratch"};
      return PostIplWindowRangeStatus::Rejected;
    }
    offset = static_cast<std::uint32_t>(window_offset);
    return PostIplWindowRangeStatus::Accepted;
  }

  PostIplWindowRangeStatus post_ipl_cpu_range(
      const cpu::CpuState& state, const std::uint32_t address,
      const std::uint32_t size, std::uint32_t& offset,
      cpu::MemoryFault& fault) const {
    const auto last = static_cast<std::uint64_t>(address) + size - 1U;
    if (size == 0U || last > std::numeric_limits<std::uint32_t>::max()) {
      return PostIplWindowRangeStatus::Outside;
    }
    machine::AddressTranslation first{};
    machine::AddressTranslation final{};
    try {
      const auto privilege = machine_privilege(state);
      first = map.translate(address, privilege);
      final = map.translate(static_cast<std::uint32_t>(last), privilege);
    } catch (const machine::AddressError& error) {
      constexpr std::uint32_t kK1Base = 0xA0000000U;
      constexpr std::uint32_t kK2Base = 0xC0000000U;
      constexpr std::uint32_t kPhysicalAddressMask = 0x1fffffffU;
      const auto physical = address & kPhysicalAddressMask;
      const auto window_begin =
          static_cast<std::uint64_t>(kPostIplBootDataWindowPhysicalBase);
      const auto profile_window_end = window_begin + boot_rom_size_bytes;
      const bool names_k1_boot_data =
          address >= kK1Base && address < kK2Base &&
          static_cast<std::uint64_t>(physical) >= window_begin &&
          static_cast<std::uint64_t>(physical) < profile_window_end;
      if (!names_k1_boot_data) return PostIplWindowRangeStatus::Outside;
      fault = {cpu::MemoryFaultKind::AddressError, error.address(), error.what()};
      return PostIplWindowRangeStatus::Rejected;
    }
    if (first.region != machine::PhysicalRegion::BootRom &&
        final.region != machine::PhysicalRegion::BootRom) {
      return PostIplWindowRangeStatus::Outside;
    }
    if (first.region != machine::PhysicalRegion::BootRom ||
        final.region != machine::PhysicalRegion::BootRom ||
        final.physical_address != first.physical_address + size - 1U) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "CPU access crosses the post-IPL boot data window boundary"};
      return PostIplWindowRangeStatus::Rejected;
    }
    if (state.core != cpu::CoreId::Main) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "post-IPL boot data window CPU access is Main-core only"};
      return PostIplWindowRangeStatus::Rejected;
    }
    if (state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::AddressError, address,
               "post-IPL boot data window CPU access requires kernel privilege"};
      return PostIplWindowRangeStatus::Rejected;
    }
    if (first.segment != machine::VirtualSegment::K1 ||
        final.segment != machine::VirtualSegment::K1 ||
        first.cache_policy != machine::CachePolicy::Uncached ||
        final.cache_policy != machine::CachePolicy::Uncached) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "post-IPL boot data window admits only the uncached K1 alias"};
      return PostIplWindowRangeStatus::Rejected;
    }
    if (!(size == 1U || size == 2U || size == 4U)) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "post-IPL boot data window admits only scalar CPU data access"};
      return PostIplWindowRangeStatus::Rejected;
    }
    if ((address & (size - 1U)) != 0U) {
      fault = {cpu::MemoryFaultKind::AddressError, address,
               "post-IPL boot data window scalar access is misaligned"};
      return PostIplWindowRangeStatus::Rejected;
    }
    return post_ipl_physical_range(first.physical_address, size, offset, fault);
  }

  bool post_ipl_range_known(const std::uint32_t offset,
                            const std::uint32_t size) const noexcept {
    const auto& valid = post_ipl_boot_data_window->valid;
    if (static_cast<std::uint64_t>(offset) + size > valid.size()) {
      return false;
    }
    return std::all_of(valid.begin() + offset, valid.begin() + offset + size,
                       [](const std::uint8_t byte) { return byte != 0U; });
  }

  bool post_ipl_read(const std::uint32_t offset, const std::uint32_t size,
                     std::uint32_t& value) const {
    if (!post_ipl_range_known(offset, size)) return false;
    const auto& bytes = post_ipl_boot_data_window->bytes;
    std::uint32_t observed = 0U;
    for (std::uint32_t byte = 0U; byte < size; ++byte) {
      observed |= static_cast<std::uint32_t>(bytes[offset + byte])
                  << (byte * 8U);
    }
    value = observed;
    return true;
  }

  void post_ipl_write(const std::uint32_t offset, const std::uint32_t value,
                      const std::uint32_t size) {
    auto& bytes = post_ipl_boot_data_window->bytes;
    auto& valid = post_ipl_boot_data_window->valid;
    for (std::uint32_t byte = 0U; byte < size; ++byte) {
      bytes[offset + byte] =
          static_cast<std::uint8_t>(value >> (byte * 8U));
      valid[offset + byte] = 1U;
    }
  }

  bool physical_range(const std::uint32_t address, const std::uint32_t size,
                      std::uint32_t& canonical,
                      cpu::MemoryFault& fault) const {
    constexpr std::uint32_t kPhysicalAddressMask = 0x1fffffffU;
    const auto begin = static_cast<std::uint64_t>(address);
    const auto end = begin + size;
    if (address > kPhysicalAddressMask || size == 0U || end < begin ||
        end > static_cast<std::uint64_t>(
                  std::numeric_limits<std::uint32_t>::max()) + 1U) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "physical access is outside implemented memory"};
      return false;
    }
    machine::AddressTranslation first{};
    machine::AddressTranslation final{};
    try {
      first = map.translate(address, machine::PrivilegeMode::User);
      final = map.translate(static_cast<std::uint32_t>(end - 1U),
                            machine::PrivilegeMode::User);
    } catch (const machine::AddressError&) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "physical access is outside implemented memory"};
      return false;
    }
    if (!implemented_translation(first) ||
        !implemented_translation(final) || first.region != final.region ||
        (first.region == machine::PhysicalRegion::Vram &&
         first.vram_view != final.vram_view) ||
        final.physical_address != first.physical_address + size - 1U) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "physical access targets an unimplemented region or VRAM view"};
      return false;
    }
    canonical = canonical_address(first);
    return true;
  }

  bool qualify_main_ram_cpu_access(const cpu::CpuState& state,
                                   const std::uint32_t physical_address,
                                   const std::uint32_t size,
                                   const MainRamAccessKind kind,
                                   cpu::MemoryFault& fault) const {
    if (mmio == nullptr) {
      fault = {};
      return true;
    }
    return mmio->qualify_main_ram_cpu_access(state, physical_address, size,
                                             kind, fault);
  }

  bool qualify_main_ram_device_access(const std::uint32_t physical_address,
                                      const std::uint32_t size,
                                      const DeviceBusMaster master,
                                      cpu::MemoryFault& fault) const {
    if (mmio == nullptr) {
      fault = {};
      return true;
    }
    return mmio->qualify_main_ram_device_access(physical_address, size, master,
                                                fault);
  }

  std::vector<std::uint8_t>& backing(
      const std::uint32_t canonical_address) noexcept {
    return canonical_address >= kMainRamPhysicalBase ? ram : vram;
  }

  const std::vector<std::uint8_t>& backing(
      const std::uint32_t canonical_address) const noexcept {
    return canonical_address >= kMainRamPhysicalBase ? ram : vram;
  }

  static std::size_t backing_offset(
      const std::uint32_t canonical_address) noexcept {
    const auto base = canonical_address >= kMainRamPhysicalBase
                          ? kMainRamPhysicalBase
                          : kVramPhysicalBase;
    return static_cast<std::size_t>(canonical_address - base);
  }

  bool translate_span(const cpu::CpuState& state,
                      const std::uint32_t address,
                      const std::uint32_t size,
                      machine::AddressTranslation& translation,
                      cpu::MemoryFault& fault,
                      const bool allow_mmio = false) const {
    if (size == 0U || size > 16U) {
      fault = {cpu::MemoryFaultKind::AddressError, address,
               "CPU access size is outside one to sixteen bytes"};
      return false;
    }
    const auto last = static_cast<std::uint64_t>(address) + size - 1U;
    if (last > std::numeric_limits<std::uint32_t>::max()) {
      fault = {cpu::MemoryFaultKind::AddressError, address,
               "CPU scalar access wraps the virtual address space"};
      return false;
    }
    try {
      translation = map.translate(address, machine_privilege(state));
      const auto final = map.translate(static_cast<std::uint32_t>(last),
                                       machine_privilege(state));
      const bool scalar_mmio = allow_mmio && mmio != nullptr &&
          translation.region == machine::PhysicalRegion::Mmio &&
          final.region == machine::PhysicalRegion::Mmio &&
          state.core == cpu::CoreId::Main &&
          state.effective_privilege() == cpu::PrivilegeMode::Kernel &&
          translation.cache_policy == machine::CachePolicy::Uncached &&
          (size == 1U || size == 2U || size == 4U) &&
          (address & (size - 1U)) == 0U;
      if ((!scalar_mmio && (!implemented_translation(translation) ||
                            !implemented_translation(final))) ||
          final.region != translation.region ||
          (translation.region == machine::PhysicalRegion::Vram &&
           final.vram_view != translation.vram_view) ||
          final.cache_policy != translation.cache_policy ||
          final.physical_address != translation.physical_address + size - 1U) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "CPU access targets an unimplemented region or VRAM view"};
        return false;
      }
      translation.physical_address = canonical_address(translation);
    } catch (const machine::AddressError& error) {
      fault = {cpu::MemoryFaultKind::AddressError, error.address(),
               error.what()};
      return false;
    }
    return true;
  }

  bool translate(const cpu::CpuState& state, const std::uint32_t address,
                 const std::uint32_t size,
                 machine::AddressTranslation& translation,
                 cpu::MemoryFault& fault) const {
    if (size == 0U || size > 4U) {
      fault = {cpu::MemoryFaultKind::AddressError, address,
               "CPU scalar access size is outside one to four bytes"};
      return false;
    }
    return translate_span(state, address, size, translation, fault, true);
  }

  std::uint32_t bus_read(const std::uint32_t physical_address,
                         const std::uint32_t size) const {
    const auto& bytes = backing(physical_address);
    const auto offset = backing_offset(physical_address);
    std::uint32_t value = 0U;
    for (std::uint32_t byte = 0U; byte < size; ++byte) {
      value |= static_cast<std::uint32_t>(bytes[offset + byte])
               << (byte * 8U);
    }
    return value;
  }

  void bus_write(const std::uint32_t physical_address,
                 const std::uint32_t value, const std::uint32_t size) {
    auto& bytes = backing(physical_address);
    const auto offset = backing_offset(physical_address);
    for (std::uint32_t byte = 0U; byte < size; ++byte) {
      bytes[offset + byte] =
          static_cast<std::uint8_t>(value >> (byte * 8U));
    }
  }

  void writeback(FunctionalCache& cache, CacheLine& line,
                 const std::size_t set_index) {
    if (!line.valid || !line.dirty) return;
    const auto physical_base =
        (static_cast<std::size_t>(line.tag) * cache.geometry.set_count +
         set_index) *
        cache.geometry.line_size;
    auto& bytes = backing(static_cast<std::uint32_t>(physical_base));
    const auto offset = backing_offset(static_cast<std::uint32_t>(physical_base));
    std::copy(line.bytes.begin(), line.bytes.end(), bytes.begin() + offset);
    line.dirty = false;
  }

  static std::uint64_t next_age(FunctionalCache& cache) {
    if (cache.clock == std::numeric_limits<std::uint64_t>::max()) {
      std::vector<CacheLine*> valid;
      for (auto& set : cache.sets) {
        for (auto& line : set) {
          if (line.valid) valid.push_back(&line);
        }
      }
      std::stable_sort(valid.begin(), valid.end(),
                       [](const CacheLine* left, const CacheLine* right) {
                         return left->age < right->age;
                       });
      cache.clock = 0U;
      for (auto* line : valid) line->age = ++cache.clock;
    }
    return ++cache.clock;
  }

  CacheLine& find_or_fill(FunctionalCache& cache,
                          const std::uint32_t physical_address) {
    const auto line_number =
        static_cast<std::size_t>(physical_address) / cache.geometry.line_size;
    const auto set_index = line_number % cache.geometry.set_count;
    const auto tag = static_cast<std::uint32_t>(
        line_number / cache.geometry.set_count);
    auto& set = cache.sets[set_index];
    for (auto& line : set) {
      if (line.valid && line.tag == tag) {
        line.age = next_age(cache);
        return line;
      }
    }
    auto victim = std::find_if(set.begin(), set.end(),
                               [](const CacheLine& line) {
                                 return !line.valid;
                               });
    if (victim == set.end()) {
      victim = std::min_element(
          set.begin(), set.end(),
          [](const CacheLine& left, const CacheLine& right) {
            return left.age < right.age;
          });
      writeback(cache, *victim, set_index);
    }
    bump_set_generation(cache, set_index);
    const auto physical_base = line_number * cache.geometry.line_size;
    const auto canonical_base = static_cast<std::uint32_t>(physical_base);
    const auto& bytes = backing(canonical_base);
    const auto offset = backing_offset(canonical_base);
    std::copy_n(bytes.begin() + offset, cache.geometry.line_size,
                victim->bytes.begin());
    victim->tag = tag;
    victim->age = next_age(cache);
    victim->valid = true;
    victim->dirty = false;
    return *victim;
  }

  std::uint32_t cached_read(FunctionalCache& cache,
                            const std::uint32_t physical_address,
                            const std::uint32_t size) {
    std::uint32_t value = 0U;
    for (std::uint32_t byte = 0U; byte < size; ++byte) {
      auto& line = find_or_fill(cache, physical_address + byte);
      const auto offset = static_cast<std::size_t>(physical_address + byte) %
                          cache.geometry.line_size;
      value |= static_cast<std::uint32_t>(line.bytes[offset]) << (byte * 8U);
    }
    return value;
  }

  static void write_resident_scalar(
      FunctionalCache& cache, CacheLine& line,
      const std::uint32_t physical_address, const std::uint32_t value,
      const std::uint32_t size, const bool touch_each_byte) {
    for (std::uint32_t byte = 0U; byte < size; ++byte) {
      const auto offset =
          static_cast<std::size_t>(physical_address + byte) %
          cache.geometry.line_size;
      line.bytes[offset] =
          static_cast<std::uint8_t>(value >> (byte * 8U));
      line.dirty = true;
      if (touch_each_byte) line.age = next_age(cache);
    }
  }

  void cached_write(FunctionalCache& cache,
                    const std::uint32_t physical_address,
                    const std::uint32_t value, const std::uint32_t size) {
    for (std::uint32_t byte = 0U; byte < size; ++byte) {
      auto& line = find_or_fill(cache, physical_address + byte);
      write_resident_scalar(cache, line, physical_address + byte,
                            value >> (byte * 8U), 1U, false);
    }
  }

  void operate(FunctionalCache& cache, const CacheOperation operation,
               const std::uint32_t physical_address,
               const std::uint32_t size) {
    const auto first =
        static_cast<std::size_t>(physical_address) / cache.geometry.line_size;
    const auto last = static_cast<std::size_t>(physical_address + size - 1U) /
                      cache.geometry.line_size;
    for (auto line_number = first; line_number <= last; ++line_number) {
      const auto set_index = line_number % cache.geometry.set_count;
      const auto tag = static_cast<std::uint32_t>(
          line_number / cache.geometry.set_count);
      bool identity_changed = false;
      for (auto& line : cache.sets[set_index]) {
        if (!line.valid || line.tag != tag) continue;
        if (operation == CacheOperation::DataWriteback ||
            operation == CacheOperation::DataWritebackInvalidate) {
          writeback(cache, line, set_index);
        }
        if (operation != CacheOperation::DataWriteback) {
          line.valid = false;
          line.dirty = false;
          identity_changed = true;
        }
      }
      if (identity_changed) bump_set_generation(cache, set_index);
    }
  }

  void drain(FunctionalCache& cache) {
    for (std::size_t set = 0U; set < cache.sets.size(); ++set) {
      for (auto& line : cache.sets[set]) writeback(cache, line, set);
    }
  }

  static void invalidate(FunctionalCache& cache) {
    for (std::size_t set_index = 0U; set_index < cache.sets.size();
         ++set_index) {
      auto& set = cache.sets[set_index];
      bool identity_changed = false;
      for (auto& line : set) {
        identity_changed = identity_changed || line.valid;
        line.valid = false;
        line.dirty = false;
      }
      if (identity_changed) bump_set_generation(cache, set_index);
    }
  }

  bool execute_oldest_valid_data_index_writeback_invalidate(
      const std::size_t set_index) {
    auto& set = main.data.sets[set_index];
    auto selected = set.end();
    for (auto candidate = set.begin(); candidate != set.end(); ++candidate) {
      if (!candidate->valid) continue;
      if (selected == set.end() || candidate->age < selected->age) {
        selected = candidate;
      }
    }
    if (selected == set.end()) return false;
    writeback(main.data, *selected, set_index);
    selected->valid = false;
    selected->dirty = false;
    bump_set_generation(main.data, set_index);
    return true;
  }

  bool execute_containing_data_writeback(
      const std::uint32_t physical_line_base) {
    auto& cache = main.data;
    const auto line_number =
        static_cast<std::size_t>(physical_line_base) / cache.geometry.line_size;
    const auto set_index = line_number % cache.geometry.set_count;
    const auto tag = static_cast<std::uint32_t>(
        line_number / cache.geometry.set_count);
    auto& set = cache.sets[set_index];
    for (auto& line : set) {
      if (!line.valid || line.tag != tag) continue;
      if (!line.dirty) return false;
      writeback(cache, line, set_index);
      bump_set_generation(cache, set_index);
      return true;
    }
    return false;
  }

  bool execute_containing_data_writeback_invalidate(
      const std::uint32_t physical_line_base) {
    auto& cache = main.data;
    const auto line_number =
        static_cast<std::size_t>(physical_line_base) / cache.geometry.line_size;
    const auto set_index = line_number % cache.geometry.set_count;
    const auto tag = static_cast<std::uint32_t>(
        line_number / cache.geometry.set_count);
    auto& set = cache.sets[set_index];
    for (auto& line : set) {
      if (!line.valid || line.tag != tag) continue;
      if (line.dirty) writeback(cache, line, set_index);
      // The physical probe qualifies visibility, writeback and invalidation.
      // Retaining invalid bytes and age is an internal representation choice.
      line.valid = false;
      line.dirty = false;
      bump_set_generation(cache, set_index);
      return true;
    }
    return false;
  }

  // HW-CACHE1B-BFC-001 admits one additional CACHE 0x1B operand class: a
  // containing line that lies wholly inside the staged memlmd A00 boot-data
  // scratch, reached through K1. Hardware showed no fill, no eviction, no
  // writeback and no tag or state change for that word.
  bool qualified_boot_data_scratch_writeback_invalidate_line(
      const machine::AddressTranslation& first,
      const machine::AddressTranslation& last,
      const std::uint32_t line_size) const noexcept {
    if (main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::
                ContainingLine01gWithBootDataScratchMiss &&
        main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::
                ContainingLine01gWithMemlmdBuffersMiss &&
        main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::
                ContainingLine01gWithMemlmdScratchTailMiss) {
      return false;
    }
    if (first.segment != machine::VirtualSegment::K1 ||
        last.segment != machine::VirtualSegment::K1 ||
        first.cache_policy != machine::CachePolicy::Uncached ||
        last.cache_policy != machine::CachePolicy::Uncached ||
        first.region != machine::PhysicalRegion::BootRom ||
        last.region != machine::PhysicalRegion::BootRom ||
        last.physical_address != first.physical_address + (line_size - 1U)) {
      return false;
    }
    if (!post_ipl_boot_data_window.has_value() ||
        !post_ipl_boot_data_window->writable_scratch.has_value()) {
      return false;
    }
    const auto& scratch = *post_ipl_boot_data_window->writable_scratch;
    const auto scratch_base =
        static_cast<std::uint64_t>(kPostIplBootDataWindowPhysicalBase) +
        static_cast<std::uint64_t>(scratch.offset);
    const auto scratch_end =
        scratch_base + static_cast<std::uint64_t>(scratch.size);
    const auto line_base = static_cast<std::uint64_t>(first.physical_address);
    const auto line_end = line_base + static_cast<std::uint64_t>(line_size);
    return line_base >= scratch_base && line_end <= scratch_end;
  }

  // The memlmd buffers are source-backed buffer extents in the explicit initial
  // 0x400-byte BootRom window.  The CACHE operand names the containing line,
  // so the two half-open source ranges select lines 0x280, 0x2c0, 0x300,
  // 0x340, 0x380, and 0x3c0.  The final line is admitted because it remains
  // wholly inside the configured initial window even though the source range
  // ends at offset 0x3f4.
  bool qualified_memlmd_buffers_writeback_invalidate_line(
      const machine::AddressTranslation& first,
      const machine::AddressTranslation& last,
      const std::uint32_t line_size) const noexcept {
    if (main_data_writeback_invalidate !=
        CacheDataWritebackInvalidatePolicy::
            ContainingLine01gWithMemlmdBuffersMiss &&
        main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::
                ContainingLine01gWithMemlmdScratchTailMiss) {
      return false;
    }
    if (first.segment != machine::VirtualSegment::K1 ||
        last.segment != machine::VirtualSegment::K1 ||
        first.cache_policy != machine::CachePolicy::Uncached ||
        last.cache_policy != machine::CachePolicy::Uncached ||
        first.region != machine::PhysicalRegion::BootRom ||
        last.region != machine::PhysicalRegion::BootRom ||
        last.physical_address != first.physical_address + (line_size - 1U)) {
      return false;
    }
    if (!post_ipl_boot_data_window.has_value()) return false;
    constexpr std::uint32_t kWindowBase =
        kPostIplBootDataWindowPhysicalBase;
    constexpr std::uint32_t kFirstBufferBegin = 0x280U;
    constexpr std::uint32_t kFirstBufferEnd = 0x310U;
    constexpr std::uint32_t kSecondBufferBegin = 0x340U;
    constexpr std::uint32_t kSecondBufferEnd = 0x3f4U;
    const auto line_base = first.physical_address;
    if (line_base < kWindowBase) return false;
    const auto line_offset = line_base - kWindowBase;
    const auto line_end = static_cast<std::uint64_t>(line_offset) + line_size;
    if (line_end > post_ipl_boot_data_window->initial_size) return false;
    const bool overlaps_first =
        line_offset < kFirstBufferEnd && line_end > kFirstBufferBegin;
    const bool overlaps_second =
        line_offset < kSecondBufferEnd && line_end > kSecondBufferBegin;
    return overlaps_first || overlaps_second;
  }

  // The firmware range helper rounds its final CACHE operand to a containing
  // line (uOFW SysMem start.S:690-700). That is a tag lookup, not a read of the
  // complete line's backing bytes. The versioned source/geometry inference
  // admits only the declared A00 scratch's partial last line, with an operand
  // still inside the scratch. The original physical map and byte knownness
  // are unchanged; the line's unmapped suffix is never translated or accessed.
  bool qualified_memlmd_scratch_tail_writeback_invalidate_line(
      const machine::AddressTranslation& first,
      const std::uint32_t effective_address,
      const std::uint32_t line_size) const noexcept {
    if (main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::
                ContainingLine01gWithMemlmdScratchTailMiss ||
        first.segment != machine::VirtualSegment::K1 ||
        first.cache_policy != machine::CachePolicy::Uncached ||
        first.region != machine::PhysicalRegion::BootRom ||
        !post_ipl_boot_data_window.has_value() ||
        !post_ipl_boot_data_window->writable_scratch.has_value()) {
      return false;
    }
    const auto& scratch = *post_ipl_boot_data_window->writable_scratch;
    const auto scratch_base =
        static_cast<std::uint64_t>(kPostIplBootDataWindowPhysicalBase) +
        scratch.offset;
    const auto scratch_end = scratch_base + scratch.size;
    const auto line_base = static_cast<std::uint64_t>(first.physical_address);
    const auto operand =
        static_cast<std::uint64_t>(effective_address & 0x1fffffffU);
    return line_base >= scratch_base && line_base < scratch_end &&
           line_base + line_size > scratch_end && operand >= line_base &&
           operand < scratch_end;
  }

  // The functional D-cache is tagged by physical line number and is filled
  // only through Main RAM or VRAM backing, so a BootRom line can never be
  // resident. The measured result is a miss, so assert that rather than
  // assume it: a resident match would mean the admitted class no longer
  // matches what hardware showed.
  bool qualify_boot_data_scratch_writeback_invalidate_miss(
      const std::uint32_t physical_line_base,
      const std::uint32_t effective_address, cpu::MemoryFault& fault) const {
    const auto& cache = main.data;
    const auto line_number =
        static_cast<std::size_t>(physical_line_base) / cache.geometry.line_size;
    const auto set_index = line_number % cache.geometry.set_count;
    const auto tag =
        static_cast<std::uint32_t>(line_number / cache.geometry.set_count);
    for (const auto& line : cache.sets[set_index]) {
      if (line.valid && line.tag == tag) {
        fault = {cpu::MemoryFaultKind::BusError, effective_address,
                 "CACHE data writeback-invalidate boot data scratch line is resident; only the measured miss is qualified"};
        return false;
      }
    }
    return true;
  }

  void execute_zero_tag_instruction_index(const std::uint32_t selector,
                                          const std::size_t set_index) {
    auto& cache = main.instruction;
    if (selector == 0x01U) {
      for (auto& line : cache.sets[set_index]) {
        if (!line.valid) continue;
        line.valid = false;
        line.dirty = false;
      }
      bump_set_generation(cache, set_index);
      return;
    }
  }

  bool execute_oldest_valid_instruction_index_invalidate(
      const std::size_t set_index) {
    auto& set = main.instruction.sets[set_index];
    auto selected = set.end();
    for (auto candidate = set.begin(); candidate != set.end(); ++candidate) {
      if (!candidate->valid) continue;
      if (selected == set.end() || candidate->age < selected->age) {
        selected = candidate;
      }
    }
    if (selected == set.end()) return false;
    selected->valid = false;
    selected->dirty = false;
    bump_set_generation(main.instruction, set_index);
    return true;
  }

  bool execute_containing_instruction_hit_invalidate(
      const std::uint32_t physical_line_base) {
    auto& cache = main.instruction;
    const auto line_number =
        static_cast<std::size_t>(physical_line_base) / cache.geometry.line_size;
    const auto set_index = line_number % cache.geometry.set_count;
    const auto tag = static_cast<std::uint32_t>(
        line_number / cache.geometry.set_count);
    auto& set = cache.sets[set_index];
    for (auto& line : set) {
      if (!line.valid || line.tag != tag) continue;
      // The physical CACHE8 rows qualify only fetch-visible invalidation. The
      // retained invalid-line bytes and replacement age are an internal,
      // checkpoint-visible representation choice, not hardware evidence.
      line.valid = false;
      line.dirty = false;
      bump_set_generation(cache, set_index);
      return true;
    }
    return false;
  }

  void execute_retain_selected_line_create_dirty(
      const std::uint32_t physical_line_base) {
    auto& cache = main.data;
    const auto line_number =
        static_cast<std::size_t>(physical_line_base) / cache.geometry.line_size;
    const auto set_index = line_number % cache.geometry.set_count;
    const auto tag = static_cast<std::uint32_t>(
        line_number / cache.geometry.set_count);
    auto& set = cache.sets[set_index];
    for (auto& line : set) {
      if (line.valid && line.tag == tag) {
        line.dirty = true;
        line.age = next_age(cache);
        bump_set_generation(cache, set_index);
        return;
      }
    }
    auto selected = std::find_if(set.begin(), set.end(),
                                 [](const CacheLine& line) {
                                   return !line.valid;
                                 });
    if (selected == set.end()) {
      selected = std::min_element(
          set.begin(), set.end(),
          [](const CacheLine& left, const CacheLine& right) {
            return left.age < right.age;
          });
      writeback(cache, *selected, set_index);
    }
    selected->tag = tag;
    selected->valid = true;
    selected->dirty = true;
    selected->age = next_age(cache);
    bump_set_generation(cache, set_index);
  }
};

static_assert(std::is_nothrow_move_constructible_v<PostSealModuleRecord>);

MachineMemory::MachineMemory(machine::MachineProfile profile,
                             CacheProfile cache_profile,
                             std::unique_ptr<MmioDevice> mmio) {
  const auto ram_size =
      static_cast<std::size_t>(profile.identity().ram_size_bytes);
  validate_geometry(cache_profile.main_cpu, ram_size);
  if (cache_profile.media_engine_geometry_pinned) {
    validate_geometry(cache_profile.media_engine, ram_size);
  }
  impl_ = std::make_unique<Impl>(profile, cache_profile, std::move(mmio),
                                 std::nullopt);
  if (impl_->mmio != nullptr) {
    impl_->mmio->bind_memory(*this);
  }
}

MachineMemory::MachineMemory(machine::MachineProfile profile,
                             CacheProfile cache_profile,
                             PostIplBootDataWindowConfig boot_data_window,
                             std::unique_ptr<MmioDevice> mmio) {
  const auto ram_size =
      static_cast<std::size_t>(profile.identity().ram_size_bytes);
  validate_geometry(cache_profile.main_cpu, ram_size);
  if (cache_profile.media_engine_geometry_pinned) {
    validate_geometry(cache_profile.media_engine, ram_size);
  }
  impl_ = std::make_unique<Impl>(profile, cache_profile, std::move(mmio),
                                 std::move(boot_data_window));
  if (impl_->mmio != nullptr) {
    impl_->mmio->bind_memory(*this);
  }
}

MachineMemory::~MachineMemory() = default;

bool operator==(const CosimMemoryCheckpoint& left,
                const CosimMemoryCheckpoint& right) noexcept {
  return left.aggregate_digest == right.aggregate_digest &&
         left.physical_ram_digest == right.physical_ram_digest &&
         left.physical_vram_digest == right.physical_vram_digest &&
         left.main_data_cache_digest == right.main_data_cache_digest &&
         left.main_instruction_cache_digest ==
             right.main_instruction_cache_digest &&
         left.media_engine_data_cache_digest ==
             right.media_engine_data_cache_digest &&
         left.media_engine_instruction_cache_digest ==
             right.media_engine_instruction_cache_digest &&
         left.control_state_digest == right.control_state_digest &&
         left.physical_ram == right.physical_ram &&
         left.physical_vram == right.physical_vram &&
         left.main_data_cache == right.main_data_cache &&
         left.main_instruction_cache == right.main_instruction_cache &&
         left.media_engine_data_cache == right.media_engine_data_cache &&
         left.media_engine_instruction_cache ==
             right.media_engine_instruction_cache &&
         left.control_state == right.control_state &&
         left.media_engine_present == right.media_engine_present;
}

bool operator!=(const CosimMemoryCheckpoint& left,
                const CosimMemoryCheckpoint& right) noexcept {
  return !(left == right);
}

std::optional<std::uint32_t> MachineMemory::cached_main_ram_span_offset(
    const cpu::CpuState& state, const std::uint32_t address,
    const std::uint32_t size) const noexcept {
  const auto privilege = state.effective_privilege();
  if ((state.core != cpu::CoreId::Main &&
       state.core != cpu::CoreId::MediaEngine) ||
      !privilege.has_value() ||
      (state.core == cpu::CoreId::MediaEngine &&
       !impl_->media_engine_geometry_pinned)) {
    return std::nullopt;
  }
  const auto mode = *privilege == cpu::PrivilegeMode::Kernel
                        ? machine::PrivilegeMode::Kernel
                        : machine::PrivilegeMode::User;
  const auto offset = impl_->map.cached_main_ram_span_offset(address, size, mode);
  if (!offset.has_value()) return std::nullopt;
  cpu::MemoryFault fault;
  if (!impl_->qualify_main_ram_cpu_access(
          state, kMainRamPhysicalBase + *offset, size,
          MainRamAccessKind::CpuDataRead, fault)) {
    return std::nullopt;
  }
  return offset;
}

cpu::MemoryCapabilityStatus MachineMemory::begin_dispatch(
    const void* owner, const std::uint64_t invocation_generation,
    const cpu::CpuState& state,
    cpu::MemoryDispatchToken& token) noexcept {
  const auto privilege = state.effective_privilege();
  if (owner == nullptr || invocation_generation == 0U ||
      invocation_generation == std::numeric_limits<std::uint64_t>::max() ||
      impl_->dispatch_owner != nullptr || impl_->captured_fetch_pending ||
      (state.core != cpu::CoreId::Main &&
       state.core != cpu::CoreId::MediaEngine) ||
      (state.core == cpu::CoreId::MediaEngine &&
       !impl_->media_engine_geometry_pinned) ||
      !privilege.has_value() ||
      (impl_->installation_owner != nullptr &&
       !impl_->installation_sealed)) {
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  if (!dispatch_epoch_available(impl_->dispatch_epoch)) {
    return cpu::MemoryCapabilityStatus::Unsupported;
  }

  const auto epoch = impl_->dispatch_epoch + 1U;
  const auto cookie = kDispatchTokenMagic ^ pointer_word(this) ^
                      pointer_word(owner) ^ pointer_word(&token) ^
                      invocation_generation ^ epoch;
  std::array<std::uint64_t, 8> encoded = {
      kDispatchTokenMagic,
      pointer_word(this),
      pointer_word(owner),
      invocation_generation,
      epoch,
      static_cast<std::uint64_t>(state.core),
      privilege_word(*privilege),
      cookie,
  };

  impl_->dispatch_owner = owner;
  impl_->dispatch_epoch = epoch;
  impl_->active_invocation_generation = invocation_generation;
  impl_->active_dispatch_epoch = epoch;
  impl_->dispatch_core = state.core;
  impl_->dispatch_privilege = *privilege;
  impl_->revoke_lease();
  impl_->runtime_accessed = true;
  token_words(token) = encoded;
  return cpu::MemoryCapabilityStatus::Success;
}

bool MachineMemory::dispatch_active(
    const void* owner, const cpu::MemoryDispatchToken& token,
    const cpu::CpuState& state) const noexcept {
  const auto privilege = state.effective_privilege();
  if (owner == nullptr || impl_->dispatch_owner != owner ||
      !privilege.has_value() || state.core != impl_->dispatch_core ||
      *privilege != impl_->dispatch_privilege) {
    return false;
  }
  const auto& words = token_words(token);
  const auto expected_cookie =
      kDispatchTokenMagic ^ pointer_word(this) ^ pointer_word(owner) ^
      pointer_word(&token) ^ impl_->active_invocation_generation ^
      impl_->active_dispatch_epoch;
  return words[0] == kDispatchTokenMagic &&
         words[1] == pointer_word(this) &&
         words[2] == pointer_word(owner) &&
         words[3] == impl_->active_invocation_generation &&
         words[4] == impl_->active_dispatch_epoch &&
         words[5] == static_cast<std::uint64_t>(state.core) &&
         words[6] == privilege_word(*privilege) &&
         words[7] == expected_cookie;
}

cpu::MemoryCapabilityStatus MachineMemory::release_dispatch(
    const void* owner,
    const cpu::MemoryDispatchToken& token) noexcept {
  if (owner == nullptr || impl_->dispatch_owner != owner) {
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  const auto& words = token_words(token);
  const auto expected_cookie =
      kDispatchTokenMagic ^ pointer_word(this) ^ pointer_word(owner) ^
      pointer_word(&token) ^ impl_->active_invocation_generation ^
      impl_->active_dispatch_epoch;
  if (words[0] != kDispatchTokenMagic || words[1] != pointer_word(this) ||
      words[2] != pointer_word(owner) ||
      words[3] != impl_->active_invocation_generation ||
      words[4] != impl_->active_dispatch_epoch ||
      words[5] != static_cast<std::uint64_t>(impl_->dispatch_core) ||
      words[6] != privilege_word(impl_->dispatch_privilege) ||
      words[7] != expected_cookie) {
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  impl_->revoke_dispatch();
  return cpu::MemoryCapabilityStatus::Success;
}

cpu::MemoryCapabilityStatus MachineMemory::acquire_cached_store_lease(
    const cpu::MemoryDispatchToken& token, const cpu::CpuState& state,
    const std::uint32_t address, const std::uint32_t size,
    cpu::CachedStoreLease& lease) noexcept {
  impl_->revoke_captured_fetch();
  if (!dispatch_active(impl_->dispatch_owner, token, state) ||
      impl_->lease_outstanding) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  if ((size != 1U && size != 2U && size != 4U) ||
      (address & (size - 1U)) != 0U ||
      impl_->next_lease_nonce >=
          std::numeric_limits<std::uint64_t>::max() - 1U) {
    if (impl_->next_lease_nonce >=
        std::numeric_limits<std::uint64_t>::max() - 1U) {
      impl_->next_lease_nonce = std::numeric_limits<std::uint64_t>::max();
    }
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  const auto last = static_cast<std::uint64_t>(address) + size - 1U;
  if (last > std::numeric_limits<std::uint32_t>::max()) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }

  machine::AddressTranslation first{};
  machine::AddressTranslation final{};
  try {
    const auto mode = impl_->dispatch_privilege == cpu::PrivilegeMode::Kernel
                          ? machine::PrivilegeMode::Kernel
                          : machine::PrivilegeMode::User;
    first = impl_->map.translate(address, mode);
    final = impl_->map.translate(static_cast<std::uint32_t>(last), mode);
  } catch (...) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  if (first.region != machine::PhysicalRegion::MainRam ||
      final.region != machine::PhysicalRegion::MainRam ||
      first.cache_policy != machine::CachePolicy::Cached ||
      final.cache_policy != machine::CachePolicy::Cached ||
      final.physical_address != first.physical_address + size - 1U) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  {
    cpu::MemoryFault fault;
    if (!impl_->qualify_main_ram_cpu_access(
            state, first.physical_address, size, MainRamAccessKind::CpuDataWrite,
            fault)) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Unsupported;
    }
  }

  auto& cache = impl_->caches(state.core).data;
  const auto line_number = static_cast<std::size_t>(first.physical_address) /
                           cache.geometry.line_size;
  const auto final_line = static_cast<std::size_t>(final.physical_address) /
                          cache.geometry.line_size;
  if (line_number != final_line || !clock_can_advance(cache.clock, size)) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  const auto set_index = line_number % cache.geometry.set_count;
  const auto tag = static_cast<std::uint32_t>(
      line_number / cache.geometry.set_count);
  std::size_t way_index = 0U;
  // A retained read proof is deliberately not reinterpreted as write
  // authority.  Mixed sequences use the generic effect at the transition and
  // may authorize a fresh proof afterwards.
  if (impl_->lease_retained &&
      impl_->retained_lease_kind == Impl::RetainedLeaseKind::Load) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }

  if (impl_->lease_retained) {
    const auto& prior = lease_words(lease);
    if (prior != impl_->retained_lease ||
        prior[0] != (kCachedStoreLeaseMagic ^ pointer_word(&lease)) ||
        prior[1] != pointer_word(this) || prior[2] != token_words(token)[2] ||
        prior[3] != token_words(token)[3] ||
        prior[4] != token_words(token)[4] ||
        prior[5] != token_words(token)[5] ||
        prior[6] != token_words(token)[6] ||
        prior[15] != token_words(token)[7]) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto retained_line =
        static_cast<std::size_t>(prior[8]) / cache.geometry.line_size;
    const auto retained_set = static_cast<std::size_t>(prior[10]);
    way_index = static_cast<std::size_t>(prior[11]);
    if (retained_line != line_number || retained_set != set_index ||
        retained_set >= cache.sets.size() ||
        way_index >= cache.sets[retained_set].size() ||
        prior[12] != tag || cache.set_generations[retained_set] == 0U ||
        cache.set_generations[retained_set] != prior[13]) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Unsupported;
    }
    const auto& line = cache.sets[retained_set][way_index];
    if (!line.valid || line.tag != tag) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Unsupported;
    }
  } else {
    const auto& set = cache.sets[set_index];
    const auto resident = std::find_if(
        set.begin(), set.end(), [tag](const CacheLine& line) {
          return line.valid && line.tag == tag;
        });
    if (resident == set.end() || cache.set_generations[set_index] == 0U) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Unsupported;
    }
    way_index =
        static_cast<std::size_t>(std::distance(set.cbegin(), resident));
  }

  const auto nonce = ++impl_->next_lease_nonce;
  const auto& dispatch = token_words(token);
  std::array<std::uint64_t, 16> encoded = {
      kCachedStoreLeaseMagic ^ pointer_word(&lease),
      pointer_word(this),
      dispatch[2],
      dispatch[3],
      dispatch[4],
      dispatch[5],
      dispatch[6],
      address,
      first.physical_address,
      size,
      static_cast<std::uint64_t>(set_index),
      static_cast<std::uint64_t>(way_index),
      tag,
      cache.set_generations[set_index],
      nonce,
      dispatch[7],
  };
  impl_->outstanding_lease = encoded;
  impl_->lease_outstanding = true;
  impl_->lease_retained = false;
  impl_->retained_lease.fill(0U);
  lease_words(lease) = encoded;
  return cpu::MemoryCapabilityStatus::Success;
}

cpu::MemoryCapabilityStatus MachineMemory::commit_cached_store_lease(
    const cpu::MemoryDispatchToken& token,
    const cpu::CachedStoreLease& lease,
    const std::uint32_t value) noexcept {
  impl_->revoke_captured_fetch();
  const auto reject = [this]() noexcept {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Rejected;
  };
  if (impl_->dispatch_owner == nullptr || !impl_->lease_outstanding) {
    return reject();
  }
  const auto& dispatch = token_words(token);
  const auto expected_cookie =
      kDispatchTokenMagic ^ pointer_word(this) ^
      pointer_word(impl_->dispatch_owner) ^
      pointer_word(&token) ^ impl_->active_invocation_generation ^
      impl_->active_dispatch_epoch;
  if (dispatch[0] != kDispatchTokenMagic ||
      dispatch[1] != pointer_word(this) ||
      dispatch[2] != pointer_word(impl_->dispatch_owner) ||
      dispatch[3] != impl_->active_invocation_generation ||
      dispatch[4] != impl_->active_dispatch_epoch ||
      dispatch[5] != static_cast<std::uint64_t>(impl_->dispatch_core) ||
      dispatch[6] != privilege_word(impl_->dispatch_privilege) ||
      dispatch[7] != expected_cookie) {
    return reject();
  }
  const auto& encoded = lease_words(lease);
  if (encoded != impl_->outstanding_lease ||
      encoded[0] != (kCachedStoreLeaseMagic ^ pointer_word(&lease)) ||
      encoded[1] != pointer_word(this) || encoded[2] != dispatch[2] ||
      encoded[3] != dispatch[3] || encoded[4] != dispatch[4] ||
      encoded[5] != dispatch[5] || encoded[6] != dispatch[6] ||
      encoded[15] != dispatch[7]) {
    return reject();
  }

  auto& cache = impl_->caches(impl_->dispatch_core).data;
  const auto set_index = static_cast<std::size_t>(encoded[10]);
  const auto way_index = static_cast<std::size_t>(encoded[11]);
  const auto size = static_cast<std::uint32_t>(encoded[9]);
  const auto guest = static_cast<std::uint32_t>(encoded[7]);
  const auto canonical = static_cast<std::uint32_t>(encoded[8]);
  machine::AddressTranslation first{};
  machine::AddressTranslation final{};
  try {
    const auto mode = impl_->dispatch_privilege == cpu::PrivilegeMode::Kernel
                          ? machine::PrivilegeMode::Kernel
                          : machine::PrivilegeMode::User;
    first = impl_->map.translate(guest, mode);
    final = impl_->map.translate(guest + size - 1U, mode);
  } catch (...) {
    return reject();
  }
  const auto line_number = static_cast<std::size_t>(canonical) /
                           cache.geometry.line_size;
  if (set_index >= cache.sets.size() ||
      way_index >= cache.sets[set_index].size() ||
      (size != 1U && size != 2U && size != 4U) ||
      (guest & (size - 1U)) != 0U ||
      first.region != machine::PhysicalRegion::MainRam ||
      final.region != machine::PhysicalRegion::MainRam ||
      first.cache_policy != machine::CachePolicy::Cached ||
      final.cache_policy != machine::CachePolicy::Cached ||
      first.physical_address != canonical ||
      final.physical_address != canonical + size - 1U ||
      set_index != line_number % cache.geometry.set_count ||
      encoded[12] != line_number / cache.geometry.set_count ||
      !clock_can_advance(cache.clock, size) ||
      cache.set_generations[set_index] == 0U ||
      cache.set_generations[set_index] != encoded[13]) {
    return reject();
  }
  {
    cpu::CpuState dispatch_state(impl_->dispatch_core);
    dispatch_state.set_base_privilege(impl_->dispatch_privilege);
    cpu::MemoryFault fault;
    if (!impl_->qualify_main_ram_cpu_access(
            dispatch_state, canonical, size, MainRamAccessKind::CpuDataWrite,
            fault)) {
      return reject();
    }
  }
  auto& line = cache.sets[set_index][way_index];
  const auto offset = static_cast<std::size_t>(canonical) %
                      cache.geometry.line_size;
  if (!line.valid || line.tag != static_cast<std::uint32_t>(encoded[12]) ||
      offset + size > line.bytes.size()) {
    return reject();
  }

  // Consume authority before making the single authoritative cache effect.
  impl_->lease_outstanding = false;
  impl_->outstanding_lease.fill(0U);
  Impl::write_resident_scalar(cache, line, canonical, value, size, true);
  impl_->retained_lease = encoded;
  impl_->lease_retained = true;
  impl_->retained_lease_kind = Impl::RetainedLeaseKind::Store;
  return cpu::MemoryCapabilityStatus::Success;
}

cpu::MemoryCapabilityStatus MachineMemory::acquire_cached_load_lease(
    const cpu::MemoryDispatchToken& token, const cpu::CpuState& state,
    const std::uint32_t address, const std::uint32_t size,
    cpu::CachedLoadLease& lease) noexcept {
  impl_->revoke_captured_fetch();
  // A retained store proof is intentionally not reinterpreted as a load
  // proof.  Falling back preserves guest semantics and keeps the experiment
  // additive until a mixed-access ABI is separately justified.
  if (!dispatch_active(impl_->dispatch_owner, token, state) ||
      impl_->lease_outstanding) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  if ((size != 1U && size != 2U && size != 4U) ||
      (address & (size - 1U)) != 0U ||
      impl_->next_lease_nonce >=
          std::numeric_limits<std::uint64_t>::max() - 1U) {
    if (impl_->next_lease_nonce >=
        std::numeric_limits<std::uint64_t>::max() - 1U) {
      impl_->next_lease_nonce = std::numeric_limits<std::uint64_t>::max();
    }
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  if (impl_->lease_retained &&
      impl_->retained_lease_kind == Impl::RetainedLeaseKind::Store) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  if (impl_->lease_retained &&
      impl_->retained_lease[0] !=
          (kCachedLoadLeaseMagic ^ pointer_word(&lease))) {
    impl_->revoke_lease();
    // A different opaque object is substituted authority, not an ordinary
    // unsupported address shape.  Reject before the compiled tier can take a
    // generic path and accidentally consume an untrusted retained proof.
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  const auto last = static_cast<std::uint64_t>(address) + size - 1U;
  if (last > std::numeric_limits<std::uint32_t>::max()) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }

  machine::AddressTranslation first{};
  machine::AddressTranslation final{};
  try {
    const auto mode = impl_->dispatch_privilege == cpu::PrivilegeMode::Kernel
                          ? machine::PrivilegeMode::Kernel
                          : machine::PrivilegeMode::User;
    first = impl_->map.translate(address, mode);
    final = impl_->map.translate(static_cast<std::uint32_t>(last), mode);
  } catch (...) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  if (first.region != machine::PhysicalRegion::MainRam ||
      final.region != machine::PhysicalRegion::MainRam ||
      first.cache_policy != machine::CachePolicy::Cached ||
      final.cache_policy != machine::CachePolicy::Cached ||
      final.physical_address != first.physical_address + size - 1U) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  {
    cpu::MemoryFault fault;
    if (!impl_->qualify_main_ram_cpu_access(
            state, first.physical_address, size, MainRamAccessKind::CpuDataRead,
            fault)) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Unsupported;
    }
  }

  auto& cache = impl_->caches(state.core).data;
  const auto line_number = static_cast<std::size_t>(first.physical_address) /
                           cache.geometry.line_size;
  const auto final_line = static_cast<std::size_t>(final.physical_address) /
                          cache.geometry.line_size;
  if (line_number != final_line || !clock_can_advance(cache.clock, size)) {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  const auto set_index = line_number % cache.geometry.set_count;
  const auto tag = static_cast<std::uint32_t>(
      line_number / cache.geometry.set_count);
  std::size_t way_index = 0U;
  if (impl_->lease_retained) {
    const auto& prior = lease_words(lease);
    if (prior != impl_->retained_lease ||
        prior[0] != (kCachedLoadLeaseMagic ^ pointer_word(&lease)) ||
        prior[1] != pointer_word(this) || prior[2] != token_words(token)[2] ||
        prior[3] != token_words(token)[3] || prior[4] != token_words(token)[4] ||
        prior[5] != token_words(token)[5] || prior[6] != token_words(token)[6] ||
        prior[15] != token_words(token)[7]) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto retained_line =
        static_cast<std::size_t>(prior[8]) / cache.geometry.line_size;
    const auto retained_set = static_cast<std::size_t>(prior[10]);
    way_index = static_cast<std::size_t>(prior[11]);
    if (retained_line != line_number || retained_set != set_index ||
        retained_set >= cache.sets.size() ||
        way_index >= cache.sets[retained_set].size() || prior[12] != tag ||
        cache.set_generations[retained_set] == 0U ||
        cache.set_generations[retained_set] != prior[13]) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Unsupported;
    }
    const auto& line = cache.sets[retained_set][way_index];
    if (!line.valid || line.tag != tag) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Unsupported;
    }
  } else {
    const auto& set = cache.sets[set_index];
    const auto resident = std::find_if(
        set.begin(), set.end(), [tag](const CacheLine& line) {
          return line.valid && line.tag == tag;
        });
    if (resident == set.end() || cache.set_generations[set_index] == 0U) {
      impl_->revoke_lease();
      return cpu::MemoryCapabilityStatus::Unsupported;
    }
    way_index =
        static_cast<std::size_t>(std::distance(set.cbegin(), resident));
  }

  const auto nonce = ++impl_->next_lease_nonce;
  const auto& dispatch = token_words(token);
  std::array<std::uint64_t, 16> encoded = {
      kCachedLoadLeaseMagic ^ pointer_word(&lease), pointer_word(this),
      dispatch[2], dispatch[3], dispatch[4], dispatch[5], dispatch[6],
      address, first.physical_address, size,
      static_cast<std::uint64_t>(set_index),
      static_cast<std::uint64_t>(way_index), tag,
      cache.set_generations[set_index], nonce, dispatch[7]};
  impl_->outstanding_lease = encoded;
  impl_->lease_outstanding = true;
  impl_->lease_retained = false;
  impl_->retained_lease.fill(0U);
  lease_words(lease) = encoded;
  return cpu::MemoryCapabilityStatus::Success;
}

cpu::MemoryCapabilityStatus MachineMemory::read_cached_load_lease(
    const cpu::MemoryDispatchToken& token, const cpu::CachedLoadLease& lease,
    std::uint32_t& value) noexcept {
  impl_->revoke_captured_fetch();
  const auto reject = [this]() noexcept {
    impl_->revoke_lease();
    return cpu::MemoryCapabilityStatus::Rejected;
  };
  if (impl_->dispatch_owner == nullptr || !impl_->lease_outstanding) {
    return reject();
  }
  const auto& dispatch = token_words(token);
  const auto expected_cookie =
      kDispatchTokenMagic ^ pointer_word(this) ^
      pointer_word(impl_->dispatch_owner) ^ pointer_word(&token) ^
      impl_->active_invocation_generation ^ impl_->active_dispatch_epoch;
  if (dispatch[0] != kDispatchTokenMagic || dispatch[1] != pointer_word(this) ||
      dispatch[2] != pointer_word(impl_->dispatch_owner) ||
      dispatch[3] != impl_->active_invocation_generation ||
      dispatch[4] != impl_->active_dispatch_epoch ||
      dispatch[5] != static_cast<std::uint64_t>(impl_->dispatch_core) ||
      dispatch[6] != privilege_word(impl_->dispatch_privilege) ||
      dispatch[7] != expected_cookie) {
    return reject();
  }
  const auto& encoded = lease_words(lease);
  if (encoded != impl_->outstanding_lease ||
      encoded[0] != (kCachedLoadLeaseMagic ^ pointer_word(&lease)) ||
      encoded[1] != pointer_word(this) || encoded[2] != dispatch[2] ||
      encoded[3] != dispatch[3] || encoded[4] != dispatch[4] ||
      encoded[5] != dispatch[5] || encoded[6] != dispatch[6] ||
      encoded[15] != dispatch[7]) {
    return reject();
  }
  auto& cache = impl_->caches(impl_->dispatch_core).data;
  const auto set_index = static_cast<std::size_t>(encoded[10]);
  const auto way_index = static_cast<std::size_t>(encoded[11]);
  const auto size = static_cast<std::uint32_t>(encoded[9]);
  const auto guest = static_cast<std::uint32_t>(encoded[7]);
  const auto canonical = static_cast<std::uint32_t>(encoded[8]);
  machine::AddressTranslation first{};
  machine::AddressTranslation final{};
  try {
    const auto mode = impl_->dispatch_privilege == cpu::PrivilegeMode::Kernel
                          ? machine::PrivilegeMode::Kernel
                          : machine::PrivilegeMode::User;
    first = impl_->map.translate(guest, mode);
    final = impl_->map.translate(guest + size - 1U, mode);
  } catch (...) {
    return reject();
  }
  const auto line_number = static_cast<std::size_t>(canonical) /
                           cache.geometry.line_size;
  if (set_index >= cache.sets.size() ||
      way_index >= cache.sets[set_index].size() ||
      (size != 1U && size != 2U && size != 4U) ||
      (guest & (size - 1U)) != 0U ||
      first.region != machine::PhysicalRegion::MainRam ||
      final.region != machine::PhysicalRegion::MainRam ||
      first.cache_policy != machine::CachePolicy::Cached ||
      final.cache_policy != machine::CachePolicy::Cached ||
      first.physical_address != canonical ||
      final.physical_address != canonical + size - 1U ||
      set_index != line_number % cache.geometry.set_count ||
      encoded[12] != line_number / cache.geometry.set_count ||
      !clock_can_advance(cache.clock, size) ||
      cache.set_generations[set_index] == 0U ||
      cache.set_generations[set_index] != encoded[13]) {
    return reject();
  }
  {
    cpu::CpuState dispatch_state(impl_->dispatch_core);
    dispatch_state.set_base_privilege(impl_->dispatch_privilege);
    cpu::MemoryFault fault;
    if (!impl_->qualify_main_ram_cpu_access(
            dispatch_state, canonical, size, MainRamAccessKind::CpuDataRead,
            fault)) {
      return reject();
    }
  }
  auto& line = cache.sets[set_index][way_index];
  const auto offset = static_cast<std::size_t>(canonical) %
                      cache.geometry.line_size;
  if (!line.valid || line.tag != static_cast<std::uint32_t>(encoded[12]) ||
      offset + size > line.bytes.size()) {
    return reject();
  }
  std::uint32_t loaded = 0U;
  for (std::uint32_t byte = 0U; byte < size; ++byte) {
    loaded |= static_cast<std::uint32_t>(line.bytes[offset + byte]) <<
              (byte * 8U);
    line.age = Impl::next_age(cache);
  }
  impl_->lease_outstanding = false;
  impl_->outstanding_lease.fill(0U);
  impl_->retained_lease = encoded;
  impl_->lease_retained = true;
  impl_->retained_lease_kind = Impl::RetainedLeaseKind::Load;
  value = loaded;
  return cpu::MemoryCapabilityStatus::Success;
}

cpu::MemoryCapabilityStatus MachineMemory::capture_compiled_fetch(
    const void* owner, const cpu::MemoryDispatchToken& token,
    const cpu::CpuState& state, const std::uint32_t address,
    cpu::CapturedFetchTicket& ticket, bool& fetched, std::uint32_t& value,
    cpu::MemoryFault& fault) {
  if (impl_->captured_fetch_pending || impl_->lease_outstanding ||
      owner == nullptr ||
      !dispatch_active(owner, token, state) || address != state.pc ||
      impl_->next_fetch_nonce >=
          std::numeric_limits<std::uint64_t>::max() - 1U) {
    return cpu::MemoryCapabilityStatus::Rejected;
  }

  std::uint32_t local_value{};
  cpu::MemoryFault local_fault;
  impl_->capturing_fetch = true;
  bool local_fetched{};
  try {
    local_fetched = fetch_u32(state, address, local_value, local_fault);
  } catch (...) {
    impl_->capturing_fetch = false;
    throw;
  }
  impl_->capturing_fetch = false;
  const auto nonce = ++impl_->next_fetch_nonce;
  const auto& dispatch = token_words(token);
  const cpu::CapturedFetchOutcome local_outcome = {
      local_fetched,
      local_fetched ? local_value : 0U,
      local_fault.kind,
      local_fault.address,
  };
  std::array<std::uint64_t, 16> encoded = {
      kCapturedFetchTicketMagic ^ pointer_word(&ticket),
      pointer_word(this),
      pointer_word(owner),
      dispatch[3],
      dispatch[4],
      dispatch[5],
      dispatch[6],
      address,
      local_outcome.fetched ? 1U : 0U,
      local_outcome.fetched
          ? local_outcome.word
          : static_cast<std::uint64_t>(local_outcome.fault_kind),
      local_outcome.fault_address,
      nonce,
      dispatch[7],
      pointer_word(&token),
      pointer_word(&state),
      kCapturedFetchTicketMagic ^ nonce ^ dispatch[7] ^ address ^
          (local_outcome.fetched
               ? local_outcome.word
               : (static_cast<std::uint64_t>(local_outcome.fault_kind) << 32U) ^
                     local_outcome.fault_address),
  };
  impl_->captured_fetch = encoded;
  impl_->captured_fetch_state = state;
  impl_->captured_fetch_address = address;
  impl_->captured_fetch_outcome = local_outcome;
  impl_->captured_fetch_pending = true;
  captured_fetch_words(ticket) = encoded;
  fetched = local_fetched;
  value = local_value;
  fault = std::move(local_fault);
  return cpu::MemoryCapabilityStatus::Success;
}

cpu::MemoryCapabilityStatus MachineMemory::accept_captured_fetch(
    const void* owner, const cpu::MemoryDispatchToken& token,
    const cpu::CapturedFetchTicket& ticket, const cpu::CpuState& state,
    const std::uint32_t address,
    cpu::CapturedFetchOutcome& outcome) noexcept {
  if (!impl_->captured_fetch_pending || owner == nullptr ||
      !dispatch_active(owner, token, state) || address != state.pc ||
      address != impl_->captured_fetch_address ||
      !cpu::same_cpu_state(state, impl_->captured_fetch_state)) {
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  const auto& encoded = captured_fetch_words(ticket);
  const auto& dispatch = token_words(token);
  if (encoded != impl_->captured_fetch ||
      encoded[0] != (kCapturedFetchTicketMagic ^ pointer_word(&ticket)) ||
      encoded[1] != pointer_word(this) || encoded[2] != pointer_word(owner) ||
      encoded[3] != dispatch[3] || encoded[4] != dispatch[4] ||
      encoded[5] != dispatch[5] || encoded[6] != dispatch[6] ||
      encoded[7] != address ||
      encoded[8] != (impl_->captured_fetch_outcome.fetched ? 1U : 0U) ||
      encoded[9] !=
          (impl_->captured_fetch_outcome.fetched
               ? impl_->captured_fetch_outcome.word
               : static_cast<std::uint64_t>(
                     impl_->captured_fetch_outcome.fault_kind)) ||
      encoded[10] != impl_->captured_fetch_outcome.fault_address ||
      encoded[12] != dispatch[7] || encoded[13] != pointer_word(&token) ||
      encoded[14] != pointer_word(&state) ||
      encoded[15] !=
          (kCapturedFetchTicketMagic ^ encoded[11] ^ dispatch[7] ^ address ^
           (impl_->captured_fetch_outcome.fetched
                ? impl_->captured_fetch_outcome.word
                : (static_cast<std::uint64_t>(
                       impl_->captured_fetch_outcome.fault_kind)
                   << 32U) ^
                      impl_->captured_fetch_outcome.fault_address))) {
    return cpu::MemoryCapabilityStatus::Rejected;
  }

  const auto accepted_outcome = impl_->captured_fetch_outcome;
  // Consume both capabilities atomically before exposing the outcome.
  impl_->revoke_dispatch();
  outcome = accepted_outcome;
  return cpu::MemoryCapabilityStatus::Success;
}

cpu::MemoryCapabilityStatus MachineMemory::abandon_captured_fetch(
    const void* owner, const cpu::CapturedFetchTicket& ticket) noexcept {
  if (!impl_->captured_fetch_pending || owner == nullptr ||
      owner != impl_->dispatch_owner ||
      captured_fetch_words(ticket) != impl_->captured_fetch) {
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  impl_->revoke_captured_fetch();
  return cpu::MemoryCapabilityStatus::Success;
}

cpu::MemoryCapabilityStatus MachineMemory::dispatch_barrier(
    const cpu::MemoryBarrierReason reason) noexcept {
  impl_->revoke_dispatch();
  switch (reason) {
    case cpu::MemoryBarrierReason::CacheOperation:
    case cpu::MemoryBarrierReason::DeviceAction:
    case cpu::MemoryBarrierReason::ScheduledEvent:
    case cpu::MemoryBarrierReason::InterruptAdmission:
    case cpu::MemoryBarrierReason::CountTimer:
    case cpu::MemoryBarrierReason::Snapshot:
    case cpu::MemoryBarrierReason::Synchronization:
      return cpu::MemoryCapabilityStatus::Success;
    default:
      return cpu::MemoryCapabilityStatus::Rejected;
  }
}


cpu::MemoryCapabilityStatus MachineMemory::execute_cache_instruction(
    const cpu::CpuState& state, const std::uint32_t selector,
    const std::uint32_t effective_address, cpu::MemoryFault& fault) {
  if (selector == 0x1aU &&
      impl_->main_data_writeback != CacheDataWritebackPolicy::Unsupported) {
    fault = {};
    if (impl_->main_data_writeback !=
        CacheDataWritebackPolicy::ContainingLine01g) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback policy is unsupported"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.core != cpu::CoreId::Main) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback is qualified only for the Main core"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE data writeback requires Main kernel privilege"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.ll_valid) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE interaction with a live LL reservation is unqualified"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.interrupt_control_valid || state.interrupt_control_enabled) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback requires an explicit disabled interrupt-control latch"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.config_valid ||
        (0x1000U << ((state.cop0.config >> 6U) & 7U)) != 0x4000U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback requires explicit Config D-cache span 0x4000"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.tag_lo_valid || !state.cop0.tag_hi_valid ||
        state.cop0.tag_lo != 0U || state.cop0.tag_hi != 0U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback requires explicit zero TagLo and TagHi"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto& geometry = impl_->main.data.geometry;
    if (geometry.line_size != 64U || geometry.set_count != 128U ||
        geometry.way_count != 2U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback requires the pinned 01g 64-byte/128-set/2-way D-cache geometry"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }

    const auto line_virtual_base =
        effective_address &
        ~static_cast<std::uint32_t>(geometry.line_size - 1U);
    const auto line_virtual_end = static_cast<std::uint64_t>(line_virtual_base) +
                                  geometry.line_size - 1U;
    if (line_virtual_end > std::numeric_limits<std::uint32_t>::max()) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE data writeback containing line wraps the virtual address space"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    machine::AddressTranslation first{};
    machine::AddressTranslation last{};
    try {
      first = impl_->map.translate(line_virtual_base,
                                   machine::PrivilegeMode::Kernel);
      last = impl_->map.translate(static_cast<std::uint32_t>(line_virtual_end),
                                  machine::PrivilegeMode::Kernel);
    } catch (const machine::AddressError& error) {
      fault = {cpu::MemoryFaultKind::AddressError, error.address(),
               error.what()};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (first.segment != machine::VirtualSegment::K0 ||
        last.segment != machine::VirtualSegment::K0 ||
        first.cache_policy != machine::CachePolicy::Cached ||
        last.cache_policy != machine::CachePolicy::Cached ||
        first.region != machine::PhysicalRegion::MainRam ||
        last.region != machine::PhysicalRegion::MainRam ||
        last.physical_address != first.physical_address +
                                     static_cast<std::uint32_t>(
                                         geometry.line_size - 1U)) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback admits only K0 Main RAM containing lines"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto physical_line_base = Impl::canonical_address(first);
    if (!impl_->qualify_main_ram_cpu_access(
            state, physical_line_base,
            static_cast<std::uint32_t>(geometry.line_size),
            MainRamAccessKind::CpuCacheOperation, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }

    if (!impl_->begin_runtime_access(effective_address, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    impl_->revoke_dispatch();
    static_cast<void>(
        impl_->execute_containing_data_writeback(physical_line_base));
    return cpu::MemoryCapabilityStatus::Success;
  }

  if (selector == 0x1bU &&
      impl_->main_data_writeback_invalidate !=
          CacheDataWritebackInvalidatePolicy::Unsupported) {
    fault = {};
    if (impl_->main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::ContainingLine01g &&
        impl_->main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::
                ContainingLine01gWithBootDataScratchMiss &&
        impl_->main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::
                ContainingLine01gWithMemlmdBuffersMiss &&
        impl_->main_data_writeback_invalidate !=
            CacheDataWritebackInvalidatePolicy::
                ContainingLine01gWithMemlmdScratchTailMiss) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback-invalidate policy is unsupported"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.core != cpu::CoreId::Main) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback-invalidate is qualified only for the Main core"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE data writeback-invalidate requires Main kernel privilege"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.ll_valid) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE interaction with a live LL reservation is unqualified"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.interrupt_control_valid) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback-invalidate requires an explicit interrupt-control latch"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.config_valid || state.cop0.config != 0x00000480U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback-invalidate requires exact Config 0x480"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.tag_lo_valid || !state.cop0.tag_hi_valid ||
        state.cop0.tag_lo != 0U || state.cop0.tag_hi != 0U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback-invalidate requires explicit zero TagLo and TagHi"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto& geometry = impl_->main.data.geometry;
    if (geometry.line_size != 64U || geometry.set_count != 128U ||
        geometry.way_count != 2U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback-invalidate requires the pinned 01g 64-byte/128-set/2-way D-cache geometry"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }

    const auto line_virtual_base =
        effective_address &
        ~static_cast<std::uint32_t>(geometry.line_size - 1U);
    const auto line_virtual_end = static_cast<std::uint64_t>(line_virtual_base) +
                                  geometry.line_size - 1U;
    if (line_virtual_end > std::numeric_limits<std::uint32_t>::max()) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE data writeback-invalidate containing line wraps the virtual address space"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto accept_checked_boot_miss = [&](const std::uint32_t line_base) {
      if (!impl_->qualify_boot_data_scratch_writeback_invalidate_miss(
              line_base, effective_address, fault) ||
          !impl_->begin_runtime_access(effective_address, fault)) {
        return cpu::MemoryCapabilityStatus::Rejected;
      }
      impl_->revoke_dispatch();
      return cpu::MemoryCapabilityStatus::Success;
    };
    machine::AddressTranslation first{};
    machine::AddressTranslation last{};
    try {
      first = impl_->map.translate(line_virtual_base,
                                   machine::PrivilegeMode::Kernel);
      if (impl_->qualified_memlmd_scratch_tail_writeback_invalidate_line(
              first, effective_address,
              static_cast<std::uint32_t>(geometry.line_size))) {
        return accept_checked_boot_miss(Impl::canonical_address(first));
      }
      last = impl_->map.translate(static_cast<std::uint32_t>(line_virtual_end),
                                  machine::PrivilegeMode::Kernel);
    } catch (const machine::AddressError& error) {
      fault = {cpu::MemoryFaultKind::AddressError, error.address(),
               error.what()};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (impl_->qualified_boot_data_scratch_writeback_invalidate_line(
            first, last, static_cast<std::uint32_t>(geometry.line_size)) ||
        impl_->qualified_memlmd_buffers_writeback_invalidate_line(
            first, last, static_cast<std::uint32_t>(geometry.line_size))) {
      // The A00 row is measured as a pure miss; the source-backed buffer class
      // uses the same checked no-effect result. No cache line, backing byte,
      // or scratch byte knownness is read or written here.
      return accept_checked_boot_miss(Impl::canonical_address(first));
    }
    if (first.segment != machine::VirtualSegment::K0 ||
        last.segment != machine::VirtualSegment::K0 ||
        first.cache_policy != machine::CachePolicy::Cached ||
        last.cache_policy != machine::CachePolicy::Cached ||
        first.region != machine::PhysicalRegion::MainRam ||
        last.region != machine::PhysicalRegion::MainRam ||
        last.physical_address != first.physical_address +
                                     static_cast<std::uint32_t>(
                                         geometry.line_size - 1U)) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE data writeback-invalidate admits only K0 Main RAM containing lines"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto physical_line_base = Impl::canonical_address(first);
    if (!impl_->qualify_main_ram_cpu_access(
            state, physical_line_base,
            static_cast<std::uint32_t>(geometry.line_size),
            MainRamAccessKind::CpuCacheOperation, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }

    if (!impl_->begin_runtime_access(effective_address, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    impl_->revoke_dispatch();
    static_cast<void>(
        impl_->execute_containing_data_writeback_invalidate(physical_line_base));
    return cpu::MemoryCapabilityStatus::Success;
  }

  if (selector == 0x18U && impl_->main_create_dirty_policy !=
                               CacheCreateDirtyPolicy::Unsupported) {
    fault = {};
    const bool cached_aliases = impl_->main_create_dirty_policy ==
        CacheCreateDirtyPolicy::RetainSelectedLineCachedAliases01g;
    if (impl_->main_create_dirty_policy !=
            CacheCreateDirtyPolicy::RetainSelectedLine01g && !cached_aliases) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE create-dirty policy is unsupported"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.core != cpu::CoreId::Main) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE create-dirty is qualified only for the Main core"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE create-dirty requires Main kernel privilege"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.ll_valid) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE interaction with a live LL reservation is unqualified"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (cached_aliases &&
        (!state.cop0.config_valid || state.cop0.config != 0x00000480U)) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE create-dirty cached-alias profile requires exact Config 0x480"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto& geometry = impl_->main.data.geometry;
    if (geometry.line_size != 64U || geometry.set_count != 128U ||
        geometry.way_count != 2U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE create-dirty requires the pinned 01g 64-byte/128-set/2-way geometry"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto line_virtual_base =
        effective_address &
        ~static_cast<std::uint32_t>(geometry.line_size - 1U);
    machine::AddressTranslation first{};
    machine::AddressTranslation last{};
    try {
      first = impl_->map.translate(line_virtual_base,
                                   machine::PrivilegeMode::Kernel);
      last = impl_->map.translate(
          line_virtual_base +
              static_cast<std::uint32_t>(geometry.line_size - 1U),
          machine::PrivilegeMode::Kernel);
    } catch (const machine::AddressError& error) {
      fault = {cpu::MemoryFaultKind::AddressError, error.address(),
               error.what()};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const bool first_supported_segment =
        first.segment == machine::VirtualSegment::K0 ||
        (cached_aliases && first.segment == machine::VirtualSegment::Ku0);
    if (!first_supported_segment || last.segment != first.segment ||
        first.cache_policy != machine::CachePolicy::Cached ||
        last.cache_policy != machine::CachePolicy::Cached ||
        first.region != machine::PhysicalRegion::MainRam ||
        last.region != machine::PhysicalRegion::MainRam ||
        last.physical_address != first.physical_address +
                                     static_cast<std::uint32_t>(
                                         geometry.line_size - 1U)) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               cached_aliases
                   ? "CACHE create-dirty admits only cached KU0/K0 Main RAM operands"
                   : "CACHE create-dirty admits only K0 Main RAM operands"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }

    if (!impl_->begin_runtime_access(effective_address, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    impl_->revoke_dispatch();
    impl_->execute_retain_selected_line_create_dirty(
        Impl::canonical_address(first));
    return cpu::MemoryCapabilityStatus::Success;
  }


  if (selector == 0x08U &&
      impl_->main_instruction_hit_invalidate_policy !=
          CacheInstructionHitInvalidatePolicy::Unsupported) {
    fault = {};
    const auto hit_invalidate_policy =
        impl_->main_instruction_hit_invalidate_policy;
    if (hit_invalidate_policy !=
            CacheInstructionHitInvalidatePolicy::ContainingLine01g &&
        hit_invalidate_policy !=
            CacheInstructionHitInvalidatePolicy::MeasuredContainingOffsets01g &&
        hit_invalidate_policy !=
            CacheInstructionHitInvalidatePolicy::SourceEnabledLatchContainingOffsets01g) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction hit-invalidate policy is unsupported"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.core != cpu::CoreId::Main) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction hit-invalidate is qualified only for the Main core"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE instruction hit-invalidate requires Main kernel privilege"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.ll_valid) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE interaction with a live LL reservation is unqualified"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const bool source_enabled_latch =
        hit_invalidate_policy == CacheInstructionHitInvalidatePolicy::
                                     SourceEnabledLatchContainingOffsets01g;
    if (!state.interrupt_control_valid ||
        (state.interrupt_control_enabled && !source_enabled_latch)) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction hit-invalidate requires an explicit disabled interrupt-control latch"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (source_enabled_latch &&
        state.interrupt_control_enabled != ((state.cop0.status & 1U) != 0U)) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction hit-invalidate requires the explicit latch to agree with Status.IE"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.config_valid || state.cop0.config != 0x00000480U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction hit-invalidate requires exact Config 0x480"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.tag_lo_valid || !state.cop0.tag_hi_valid ||
        state.cop0.tag_lo != 0U || state.cop0.tag_hi != 0U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction hit-invalidate requires explicit zero TagLo and TagHi"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto& geometry = impl_->main.instruction.geometry;
    if (geometry.line_size != 64U || geometry.set_count != 128U ||
        geometry.way_count != 2U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction hit-invalidate requires the pinned 01g 64-byte/128-set/2-way I-cache geometry"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto line_offset = effective_address &
                             static_cast<std::uint32_t>(geometry.line_size - 1U);
    if (hit_invalidate_policy ==
            CacheInstructionHitInvalidatePolicy::ContainingLine01g &&
        line_offset != 0U) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE instruction hit-invalidate effective address must be line aligned"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if ((hit_invalidate_policy ==
             CacheInstructionHitInvalidatePolicy::MeasuredContainingOffsets01g ||
         source_enabled_latch) &&
        line_offset != 0U && line_offset != 0x28U && line_offset != 0x3cU) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE instruction hit-invalidate effective address offset is outside the measured 01g set"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto line_virtual_base = effective_address &
                                   ~static_cast<std::uint32_t>(
                                       geometry.line_size - 1U);
    const auto line_virtual_end = static_cast<std::uint64_t>(line_virtual_base) +
                                  geometry.line_size - 1U;
    if (line_virtual_end > std::numeric_limits<std::uint32_t>::max()) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE instruction hit-invalidate line wraps the virtual address space"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    machine::AddressTranslation first{};
    machine::AddressTranslation last{};
    try {
      first = impl_->map.translate(line_virtual_base,
                                   machine::PrivilegeMode::Kernel);
      last = impl_->map.translate(static_cast<std::uint32_t>(line_virtual_end),
                                  machine::PrivilegeMode::Kernel);
    } catch (const machine::AddressError& error) {
      fault = {cpu::MemoryFaultKind::AddressError, error.address(),
               error.what()};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (first.segment != machine::VirtualSegment::K0 ||
        last.segment != machine::VirtualSegment::K0 ||
        first.cache_policy != machine::CachePolicy::Cached ||
        last.cache_policy != machine::CachePolicy::Cached ||
        first.region != machine::PhysicalRegion::MainRam ||
        last.region != machine::PhysicalRegion::MainRam ||
        last.physical_address != first.physical_address +
                                     static_cast<std::uint32_t>(
                                         geometry.line_size - 1U)) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction hit-invalidate admits only aligned K0 Main RAM lines"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto physical_line_base = Impl::canonical_address(first);
    if (!impl_->qualify_main_ram_cpu_access(
            state, physical_line_base,
            static_cast<std::uint32_t>(geometry.line_size),
            MainRamAccessKind::CpuCacheOperation, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }

    if (!impl_->begin_runtime_access(effective_address, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    impl_->revoke_dispatch();
    static_cast<void>(
        impl_->execute_containing_instruction_hit_invalidate(
            physical_line_base));
    return cpu::MemoryCapabilityStatus::Success;
  }

  if ((selector == 0x01U || selector == 0x03U) &&
      impl_->main_instruction_index_policy !=
          CacheInstructionIndexPolicy::Unsupported) {
    fault = {};
    if (impl_->main_instruction_index_policy !=
        CacheInstructionIndexPolicy::ZeroTagIndex01g) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction-index policy is unsupported"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.core != cpu::CoreId::Main) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction-index operation is qualified only for the Main core"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE instruction-index operation requires Main kernel privilege"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.ll_valid) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE interaction with a live LL reservation is unqualified"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.interrupt_control_valid || state.interrupt_control_enabled) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction-index operation requires an explicit disabled interrupt-control latch"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.config_valid ||
        (0x1000U << ((state.cop0.config >> 9U) & 7U)) != 0x4000U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction-index operation requires explicit Config I-cache span 0x4000"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.tag_lo_valid || !state.cop0.tag_hi_valid ||
        state.cop0.tag_lo != 0U || state.cop0.tag_hi != 0U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction-index operation requires explicit zero TagLo and TagHi"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto& geometry = impl_->main.instruction.geometry;
    if (geometry.line_size != 64U || geometry.set_count != 128U ||
        geometry.way_count != 2U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction-index operation requires the pinned 01g 64-byte/128-set/2-way I-cache geometry"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if ((effective_address & static_cast<std::uint32_t>(geometry.line_size - 1U)) !=
        0U) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE instruction-index effective address must be line aligned"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const std::uint32_t icache_index_span = 0x4000U;
    if (effective_address >= icache_index_span) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction-index admits only bare aligned indexes 0x0000..0x3fc0"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }

    if (!impl_->begin_runtime_access(effective_address, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    impl_->revoke_dispatch();
    const auto set_index = static_cast<std::size_t>(
        (effective_address & 0x1fc0U) / geometry.line_size);
    impl_->execute_zero_tag_instruction_index(selector, set_index);
    return cpu::MemoryCapabilityStatus::Success;
  }

  if (selector == 0x04U &&
      impl_->main_instruction_lru_invalidate_policy !=
          CacheInstructionLruInvalidatePolicy::Unsupported) {
    fault = {};
    if (impl_->main_instruction_lru_invalidate_policy !=
        CacheInstructionLruInvalidatePolicy::OldestValidResident01g) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction LRU-invalidate policy is unsupported"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.core != cpu::CoreId::Main) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction LRU-invalidate is qualified only for the Main core"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE instruction LRU-invalidate requires Main kernel privilege"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (state.ll_valid) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE interaction with a live LL reservation is unqualified"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.interrupt_control_valid) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction LRU-invalidate requires an explicit interrupt-control latch"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.config_valid ||
        (0x1000U << ((state.cop0.config >> 9U) & 7U)) != 0x4000U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction LRU-invalidate requires explicit Config I-cache span 0x4000"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (!state.cop0.tag_lo_valid || !state.cop0.tag_hi_valid ||
        state.cop0.tag_lo != 0U || state.cop0.tag_hi != 0U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction LRU-invalidate requires explicit zero TagLo and TagHi"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto& geometry = impl_->main.instruction.geometry;
    if (geometry.line_size != 64U || geometry.set_count != 128U ||
        geometry.way_count != 2U) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction LRU-invalidate requires the pinned 01g 64-byte/128-set/2-way I-cache geometry"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if ((effective_address & static_cast<std::uint32_t>(geometry.line_size - 1U)) !=
        0U) {
      fault = {cpu::MemoryFaultKind::AddressError, effective_address,
               "CACHE instruction LRU-invalidate effective address must be line aligned"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const std::uint32_t icache_index_span = 0x4000U;
    if (effective_address >= icache_index_span) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE instruction LRU-invalidate admits only bare aligned indexes 0x0000..0x3fc0"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }

    if (!impl_->begin_runtime_access(effective_address, fault)) {
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    impl_->revoke_dispatch();
    const auto set_index = static_cast<std::size_t>(
        (effective_address & 0x1fc0U) / geometry.line_size);
    static_cast<void>(
        impl_->execute_oldest_valid_instruction_index_invalidate(set_index));
    return cpu::MemoryCapabilityStatus::Success;
  }

  if (impl_->main_index_writeback_invalidate_policy ==
      CacheIndexWritebackInvalidatePolicy::Unsupported) {
    return cpu::MemoryCapabilityStatus::Unsupported;
  }
  fault = {};
  if (impl_->main_index_writeback_invalidate_policy !=
      CacheIndexWritebackInvalidatePolicy::OldestValidResident01g) {
    fault = {cpu::MemoryFaultKind::BusError, effective_address,
             "CACHE instruction policy is unsupported"};
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  if (selector != 0x14U) {
    fault = {cpu::MemoryFaultKind::BusError, effective_address,
             "CACHE selector is outside the bounded 01g index writeback-invalidate policy"};
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  if (state.core != cpu::CoreId::Main) {
    fault = {cpu::MemoryFaultKind::BusError, effective_address,
             "CACHE index writeback-invalidate is qualified only for the Main core"};
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  if (state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
    fault = {cpu::MemoryFaultKind::AddressError, effective_address,
             "CACHE index writeback-invalidate requires Main kernel privilege"};
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  if (state.ll_valid) {
    fault = {cpu::MemoryFaultKind::BusError, effective_address,
             "CACHE interaction with a live LL reservation is unqualified"};
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  const auto& geometry = impl_->main.data.geometry;
  if (geometry.line_size != 64U || geometry.set_count != 128U ||
      geometry.way_count != 2U) {
    fault = {cpu::MemoryFaultKind::BusError, effective_address,
             "CACHE index writeback-invalidate requires the pinned 01g 64-byte/128-set/2-way geometry"};
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  if ((effective_address & static_cast<std::uint32_t>(geometry.line_size - 1U)) !=
      0U) {
    fault = {cpu::MemoryFaultKind::AddressError, effective_address,
             "CACHE index writeback-invalidate effective address must be line aligned"};
    return cpu::MemoryCapabilityStatus::Rejected;
  }

  std::size_t set_index = 0U;
  const auto cache_span = static_cast<std::uint32_t>(
      geometry.line_size * geometry.set_count);
  if (effective_address < cache_span) {
    set_index = static_cast<std::size_t>(effective_address / geometry.line_size);
  } else {
    machine::AddressTranslation first{};
    machine::AddressTranslation last{};
    try {
      first = impl_->map.translate(effective_address,
                                   machine::PrivilegeMode::Kernel);
      last = impl_->map.translate(
          effective_address + static_cast<std::uint32_t>(geometry.line_size - 1U),
          machine::PrivilegeMode::Kernel);
    } catch (const machine::AddressError& error) {
      fault = {cpu::MemoryFaultKind::AddressError, error.address(),
               error.what()};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    if (first.segment != machine::VirtualSegment::K0 ||
        last.segment != machine::VirtualSegment::K0 ||
        first.cache_policy != machine::CachePolicy::Cached ||
        last.cache_policy != machine::CachePolicy::Cached ||
        first.region != machine::PhysicalRegion::MainRam ||
        last.region != machine::PhysicalRegion::MainRam ||
        last.physical_address != first.physical_address +
                                     static_cast<std::uint32_t>(
                                         geometry.line_size - 1U)) {
      fault = {cpu::MemoryFaultKind::BusError, effective_address,
               "CACHE index writeback-invalidate admits only bare indexes or aligned K0 Main RAM operands"};
      return cpu::MemoryCapabilityStatus::Rejected;
    }
    const auto canonical = Impl::canonical_address(first);
    const auto line_number =
        static_cast<std::size_t>(canonical) / geometry.line_size;
    set_index = line_number % geometry.set_count;
  }

  if (!impl_->begin_runtime_access(effective_address, fault)) {
    return cpu::MemoryCapabilityStatus::Rejected;
  }
  impl_->revoke_dispatch();
  static_cast<void>(
      impl_->execute_oldest_valid_data_index_writeback_invalidate(set_index));
  return cpu::MemoryCapabilityStatus::Success;
}

bool MachineMemory::preflight_local_llsc(
    const cpu::CpuState& state, const std::uint32_t address,
    cpu::MemoryFault& fault) {
  impl_->revoke_captured_fetch();
  fault = {};
  if (!impl_->core_supported(state, address, fault)) return false;
  machine::AddressTranslation first{};
  machine::AddressTranslation final{};
  try {
    const auto privilege = machine_privilege(state);
    first = impl_->map.translate(address, privilege);
    final = impl_->map.translate(address + 3U, privilege);
  } catch (const machine::AddressError& error) {
    fault = {cpu::MemoryFaultKind::BusError, error.address(),
             "local LL/SC target is outside the qualified memory model"};
    return false;
  }
  if (first.region != machine::PhysicalRegion::MainRam ||
      final.region != machine::PhysicalRegion::MainRam ||
      !impl_->implemented_translation(first) ||
      !impl_->implemented_translation(final) ||
      first.cache_policy != machine::CachePolicy::Cached ||
      final.cache_policy != machine::CachePolicy::Cached ||
      final.physical_address != first.physical_address + 3U) {
    fault = {cpu::MemoryFaultKind::BusError, address,
             "local LL/SC is qualified only for cached Main RAM"};
    return false;
  }
  if (!impl_->qualify_main_ram_cpu_access(
          state, Impl::canonical_address(first), 4U,
          MainRamAccessKind::CpuDataWrite, fault)) {
    return false;
  }
  return true;
}

bool MachineMemory::fetch_u32(const cpu::CpuState& state,
                              const std::uint32_t address,
                              std::uint32_t& value,
                              cpu::MemoryFault& fault) {
  return cpu_read(state, CpuReadKind::Instruction, address, 4U, value, fault);
}

bool MachineMemory::load(const cpu::CpuState& state,
                         const std::uint32_t address,
                         const std::uint32_t size, std::uint32_t& value,
                         cpu::MemoryFault& fault) {
  return cpu_read(state, CpuReadKind::Data, address, size, value, fault);
}

bool MachineMemory::store(const cpu::CpuState& state,
                          const std::uint32_t address,
                          const std::uint32_t value,
                          const std::uint32_t size,
                          cpu::MemoryFault& fault) {
  return cpu_write(state, address, value, size, fault);
}

bool MachineMemory::load_u32x4(
    const cpu::CpuState& state, const std::uint32_t address,
    std::array<std::uint32_t, 4>& values, cpu::MemoryFault& fault) {
  impl_->revoke_captured_fetch();
  (void)machine_privilege(state);
  fault = {};
  if (!impl_->begin_runtime_access(address, fault) ||
      !impl_->core_supported(state, address, fault)) {
    return false;
  }
  std::uint32_t boot_offset = 0U;
  const auto boot_status =
      impl_->post_ipl_cpu_range(state, address, 16U, boot_offset, fault);
  if (boot_status != Impl::PostIplWindowRangeStatus::Outside) return false;
  machine::AddressTranslation translation{};
  if (!impl_->translate_span(state, address, 16U, translation, fault)) {
    return false;
  }
  if (translation.region == machine::PhysicalRegion::MainRam &&
      !impl_->qualify_main_ram_cpu_access(
          state, translation.physical_address, 16U,
          MainRamAccessKind::CpuDataRead, fault)) {
    return false;
  }
  std::array<std::uint32_t, 4> loaded{};
  if (translation.cache_policy == machine::CachePolicy::Uncached) {
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      loaded[index] =
          impl_->bus_read(translation.physical_address + index * 4U, 4U);
    }
  } else {
    auto& cache = impl_->caches(state.core).data;
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      loaded[index] = impl_->cached_read(
          cache, translation.physical_address + index * 4U, 4U);
    }
  }
  values = loaded;
  return true;
}

bool MachineMemory::store_u32x4(
    const cpu::CpuState& state, const std::uint32_t address,
    const std::array<std::uint32_t, 4>& values, cpu::MemoryFault& fault) {
  impl_->revoke_captured_fetch();
  (void)machine_privilege(state);
  fault = {};
  if (!impl_->begin_runtime_access(address, fault) ||
      !impl_->core_supported(state, address, fault)) {
    return false;
  }
  std::uint32_t boot_offset = 0U;
  const auto boot_status =
      impl_->post_ipl_cpu_range(state, address, 16U, boot_offset, fault);
  if (boot_status != Impl::PostIplWindowRangeStatus::Outside) return false;
  machine::AddressTranslation translation{};
  if (!impl_->translate_span(state, address, 16U, translation, fault)) {
    return false;
  }
  if (translation.region == machine::PhysicalRegion::MainRam &&
      !impl_->qualify_main_ram_cpu_access(
          state, translation.physical_address, 16U,
          MainRamAccessKind::CpuDataWrite, fault)) {
    return false;
  }
  if (translation.cache_policy == machine::CachePolicy::Uncached) {
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      impl_->bus_write(translation.physical_address + index * 4U,
                       values[index], 4U);
    }
  } else {
    auto& cache = impl_->caches(state.core).data;
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      impl_->cached_write(cache,
                          translation.physical_address + index * 4U,
                          values[index], 4U);
    }
  }
  return true;
}

bool MachineMemory::load_u32x4_masked(
    const cpu::CpuState& state, const std::uint32_t aligned_address,
    const std::uint8_t word_mask,
    std::array<std::uint32_t, 4>& values,
    cpu::MemoryFault& fault) {
  impl_->revoke_captured_fetch();
  (void)machine_privilege(state);
  fault = {};
  if ((aligned_address & 15U) != 0U ||
      word_mask == 0U || (word_mask & 0xf0U) != 0U) {
    fault = {cpu::MemoryFaultKind::AddressError, aligned_address,
             "masked quad load requires one aligned nonempty word mask"};
    return false;
  }
  std::uint32_t first = 0U;
  while ((word_mask & (1U << first)) == 0U) ++first;
  std::uint32_t last = 3U;
  while ((word_mask & (1U << last)) == 0U) --last;
  const auto first_address = aligned_address + first * 4U;
  const auto span_size = (last - first + 1U) * 4U;
  if (!impl_->begin_runtime_access(first_address, fault) ||
      !impl_->core_supported(state, first_address, fault)) {
    return false;
  }
  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_cpu_range(
      state, first_address, span_size, boot_offset, fault);
  if (boot_status != Impl::PostIplWindowRangeStatus::Outside) {
    if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
      fault = {cpu::MemoryFaultKind::BusError, first_address,
               "masked quad access on the post-IPL boot data window is unsupported"};
    }
    return false;
  }
  machine::AddressTranslation translation{};
  if (!impl_->translate_span(
          state, first_address, span_size, translation, fault)) {
    return false;
  }
  if (translation.region == machine::PhysicalRegion::MainRam &&
      !impl_->qualify_main_ram_cpu_access(
          state, translation.physical_address, span_size,
          MainRamAccessKind::CpuDataRead, fault)) {
    return false;
  }
  auto loaded = values;
  if (translation.cache_policy == machine::CachePolicy::Uncached) {
    for (std::uint32_t index = first; index <= last; ++index) {
      if ((word_mask & (1U << index)) == 0U) continue;
      loaded[index] = impl_->bus_read(
          translation.physical_address + (index - first) * 4U, 4U);
    }
  } else {
    auto& cache = impl_->caches(state.core).data;
    for (std::uint32_t index = first; index <= last; ++index) {
      if ((word_mask & (1U << index)) == 0U) continue;
      loaded[index] = impl_->cached_read(
          cache, translation.physical_address + (index - first) * 4U,
          4U);
    }
  }
  values = loaded;
  return true;
}

bool MachineMemory::store_u32x4_masked(
    const cpu::CpuState& state, const std::uint32_t aligned_address,
    const std::uint8_t word_mask,
    const std::array<std::uint32_t, 4>& values,
    cpu::MemoryFault& fault) {
  impl_->revoke_captured_fetch();
  (void)machine_privilege(state);
  fault = {};
  if ((aligned_address & 15U) != 0U ||
      word_mask == 0U || (word_mask & 0xf0U) != 0U) {
    fault = {cpu::MemoryFaultKind::AddressError, aligned_address,
             "masked quad store requires one aligned nonempty word mask"};
    return false;
  }
  std::uint32_t first = 0U;
  while ((word_mask & (1U << first)) == 0U) ++first;
  std::uint32_t last = 3U;
  while ((word_mask & (1U << last)) == 0U) --last;
  const auto first_address = aligned_address + first * 4U;
  const auto span_size = (last - first + 1U) * 4U;
  if (!impl_->begin_runtime_access(first_address, fault) ||
      !impl_->core_supported(state, first_address, fault)) {
    return false;
  }
  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_cpu_range(
      state, first_address, span_size, boot_offset, fault);
  if (boot_status != Impl::PostIplWindowRangeStatus::Outside) {
    if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
      fault = {cpu::MemoryFaultKind::BusError, first_address,
               "masked quad access on the post-IPL boot data window is unsupported"};
    }
    return false;
  }
  machine::AddressTranslation translation{};
  if (!impl_->translate_span(
          state, first_address, span_size, translation, fault)) {
    return false;
  }
  if (translation.region == machine::PhysicalRegion::MainRam &&
      !impl_->qualify_main_ram_cpu_access(
          state, translation.physical_address, span_size,
          MainRamAccessKind::CpuDataWrite, fault)) {
    return false;
  }
  if (translation.cache_policy == machine::CachePolicy::Uncached) {
    for (std::uint32_t index = first; index <= last; ++index) {
      if ((word_mask & (1U << index)) == 0U) continue;
      impl_->bus_write(
          translation.physical_address + (index - first) * 4U,
          values[index], 4U);
    }
  } else {
    auto& cache = impl_->caches(state.core).data;
    for (std::uint32_t index = first; index <= last; ++index) {
      if ((word_mask & (1U << index)) == 0U) continue;
      impl_->cached_write(
          cache, translation.physical_address + (index - first) * 4U,
          values[index], 4U);
    }
  }
  return true;
}

bool MachineMemory::cpu_read(const cpu::CpuState& state,
                             const CpuReadKind kind,
                             const std::uint32_t virtual_address,
                             const std::uint32_t size, std::uint32_t& value,
                             cpu::MemoryFault& fault) {
  if (impl_->post_ipl_boot_data_window.has_value()) {
    std::uint32_t boot_offset = 0U;
    cpu::MemoryFault preflight_fault{};
    const auto boot_status = impl_->post_ipl_cpu_range(
        state, virtual_address, size, boot_offset, preflight_fault);
    if (boot_status == Impl::PostIplWindowRangeStatus::Accepted &&
        !impl_->post_ipl_range_known(boot_offset, size)) {
      fault = {cpu::MemoryFaultKind::BusError, virtual_address,
               "post-IPL boot data window read observes unknown writable scratch bytes"};
      return false;
    }
  }
  if (!impl_->capturing_fetch) impl_->revoke_captured_fetch();
  (void)machine_privilege(state);
  fault = {};
  if (!impl_->begin_runtime_access(virtual_address, fault)) return false;
  if (!impl_->core_supported(state, virtual_address, fault)) return false;
  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_cpu_range(
      state, virtual_address, size, boot_offset, fault);
  if (boot_status == Impl::PostIplWindowRangeStatus::Rejected) return false;
  if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
    if (kind != CpuReadKind::Data) {
      fault = {cpu::MemoryFaultKind::BusError, virtual_address,
               "instruction fetch from the post-IPL boot data window is unsupported"};
      return false;
    }
    std::uint32_t observed = 0U;
    if (!impl_->post_ipl_read(boot_offset, size, observed)) {
      fault = {cpu::MemoryFaultKind::BusError, virtual_address,
               "post-IPL boot data window read observes unknown writable scratch bytes"};
      return false;
    }
    value = observed;
    return true;
  }
  machine::AddressTranslation translation{};
  if (!impl_->translate(state, virtual_address, size, translation, fault)) {
    return false;
  }
  if (translation.region == machine::PhysicalRegion::MainRam &&
      !impl_->qualify_main_ram_cpu_access(
          state, translation.physical_address, size,
          kind == CpuReadKind::Instruction
              ? MainRamAccessKind::CpuInstructionFetch
              : MainRamAccessKind::CpuDataRead,
          fault)) {
    return false;
  }
  if (translation.region == machine::PhysicalRegion::Mmio) {
    if (kind != CpuReadKind::Data) {
      fault = {cpu::MemoryFaultKind::BusError, virtual_address,
               "instruction fetch from peripheral MMIO is unsupported"};
      return false;
    }
    impl_->revoke_dispatch();
    std::uint32_t observed{};
    if (!impl_->mmio->read(state, translation.physical_address, size,
                           observed, fault)) {
      fault.kind = cpu::MemoryFaultKind::BusError;
      fault.address = virtual_address;
      return false;
    }
    value = observed;
    return true;
  }
  if (translation.cache_policy == machine::CachePolicy::Uncached) {
    value = impl_->bus_read(translation.physical_address, size);
    return true;
  }
  auto& caches = impl_->caches(state.core);
  auto& cache = kind == CpuReadKind::Instruction ? caches.instruction
                                                 : caches.data;
  value = impl_->cached_read(cache, translation.physical_address, size);
  return true;
}

bool MachineMemory::cpu_write(const cpu::CpuState& state,
                              const std::uint32_t virtual_address,
                              const std::uint32_t value,
                              const std::uint32_t size,
                              cpu::MemoryFault& fault) {
  impl_->revoke_captured_fetch();
  (void)machine_privilege(state);
  fault = {};
  if (!impl_->begin_runtime_access(virtual_address, fault)) return false;
  if (!impl_->core_supported(state, virtual_address, fault)) return false;
  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_cpu_range(
      state, virtual_address, size, boot_offset, fault);
  if (boot_status == Impl::PostIplWindowRangeStatus::Rejected) return false;
  if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
    impl_->post_ipl_write(boot_offset, value, size);
    return true;
  }
  machine::AddressTranslation translation{};
  if (!impl_->translate(state, virtual_address, size, translation, fault)) {
    return false;
  }
  if (translation.region == machine::PhysicalRegion::MainRam &&
      !impl_->qualify_main_ram_cpu_access(
          state, translation.physical_address, size,
          MainRamAccessKind::CpuDataWrite, fault)) {
    return false;
  }
  if (translation.region == machine::PhysicalRegion::Mmio) {
    impl_->revoke_dispatch();
    if (!impl_->mmio->write(state, translation.physical_address, size,
                            value, fault)) {
      fault.kind = cpu::MemoryFaultKind::BusError;
      fault.address = virtual_address;
      return false;
    }
    return true;
  }
  if (translation.cache_policy == machine::CachePolicy::Uncached) {
    impl_->bus_write(translation.physical_address, value, size);
    return true;
  }
  impl_->cached_write(impl_->caches(state.core).data,
                      translation.physical_address, value, size);
  return true;
}

bool MachineMemory::cache_operation(const cpu::CpuState& state,
                                    const CacheOperation operation,
                                    const std::uint32_t virtual_address,
                                    const std::uint32_t size,
                                    cpu::MemoryFault& fault) {
  impl_->revoke_captured_fetch();
  (void)machine_privilege(state);
  fault = {};
  if (!impl_->begin_runtime_access(virtual_address, fault)) return false;
  if (!impl_->core_supported(state, virtual_address, fault)) return false;
  if (operation != CacheOperation::DataWriteback &&
      operation != CacheOperation::DataInvalidate &&
      operation != CacheOperation::DataWritebackInvalidate &&
      operation != CacheOperation::InstructionInvalidate) {
    fault = {cpu::MemoryFaultKind::BusError, virtual_address,
             "cache operation selector is unsupported"};
    return false;
  }
  if (size == 0U) {
    fault = {cpu::MemoryFaultKind::AddressError, virtual_address,
             "cache operation has an empty range"};
    return false;
  }
  const auto last = static_cast<std::uint64_t>(virtual_address) + size - 1U;
  if (last > std::numeric_limits<std::uint32_t>::max()) {
    fault = {cpu::MemoryFaultKind::AddressError, virtual_address,
             "cache operation wraps the virtual address space"};
    return false;
  }
  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_cpu_range(
      state, virtual_address, size, boot_offset, fault);
  if (boot_status != Impl::PostIplWindowRangeStatus::Outside) {
    if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
      fault = {cpu::MemoryFaultKind::BusError, virtual_address,
               "cache operation on the post-IPL boot data window is unsupported"};
    }
    return false;
  }
  machine::AddressTranslation first{};
  machine::AddressTranslation final{};
  try {
    const auto privilege = machine_privilege(state);
    first = impl_->map.translate(virtual_address, privilege);
    final = impl_->map.translate(static_cast<std::uint32_t>(last), privilege);
  } catch (const machine::AddressError& error) {
    fault = {cpu::MemoryFaultKind::AddressError, error.address(), error.what()};
    return false;
  }
  if (!impl_->implemented_translation(first) ||
      !impl_->implemented_translation(final) ||
      first.region != final.region ||
      (first.region == machine::PhysicalRegion::Vram &&
       first.vram_view != final.vram_view) ||
      final.physical_address != first.physical_address + size - 1U) {
    fault = {cpu::MemoryFaultKind::BusError, virtual_address,
             "cache operation targets an unimplemented region or VRAM view"};
    return false;
  }
  first.physical_address = Impl::canonical_address(first);
  if (first.region == machine::PhysicalRegion::MainRam &&
      !impl_->qualify_main_ram_cpu_access(
          state, first.physical_address, size,
          MainRamAccessKind::CpuCacheOperation, fault)) {
    return false;
  }
  auto& caches = impl_->caches(state.core);
  auto& cache = operation == CacheOperation::InstructionInvalidate
                    ? caches.instruction
                    : caches.data;
  impl_->revoke_dispatch();
  impl_->operate(cache, operation, first.physical_address, size);
  return true;
}

bool MachineMemory::cache_all(const cpu::CpuState& state,
                              const CacheOperation operation,
                              cpu::MemoryFault& fault) {
  impl_->revoke_captured_fetch();
  (void)machine_privilege(state);
  fault = {};
  if (!impl_->begin_runtime_access(kMainRamPhysicalBase, fault)) return false;
  if (!impl_->core_supported(state, kMainRamPhysicalBase, fault)) {
    return false;
  }
  if (operation != CacheOperation::DataWriteback &&
      operation != CacheOperation::DataInvalidate &&
      operation != CacheOperation::DataWritebackInvalidate &&
      operation != CacheOperation::InstructionInvalidate) {
    fault = {cpu::MemoryFaultKind::BusError, kMainRamPhysicalBase,
             "cache operation selector is unsupported"};
    return false;
  }
  if (!impl_->qualify_main_ram_cpu_access(
          state, kMainRamPhysicalBase, 0x00800000U,
          MainRamAccessKind::CpuCacheOperation, fault)) {
    return false;
  }
  auto& caches = impl_->caches(state.core);
  impl_->revoke_dispatch();
  if (operation == CacheOperation::InstructionInvalidate) {
    Impl::invalidate(caches.instruction);
    return true;
  }
  if (operation == CacheOperation::DataWriteback ||
      operation == CacheOperation::DataWritebackInvalidate) {
    impl_->drain(caches.data);
  }
  if (operation != CacheOperation::DataWriteback) {
    Impl::invalidate(caches.data);
  }
  return true;
}

bool MachineMemory::claim_installation(const void* owner) noexcept {
  if (owner == nullptr || impl_->runtime_accessed ||
      impl_->installation_owner != nullptr) {
    return false;
  }
  impl_->installation_owner = owner;
  impl_->installation_sealed = false;
  return true;
}

void MachineMemory::abandon_installation(const void* owner) noexcept {
  if (owner == impl_->installation_owner && !impl_->installation_sealed) {
    impl_->installation_owner = nullptr;
  }
}

bool MachineMemory::seal_installation(const void* owner) noexcept {
  if (owner != impl_->installation_owner || impl_->installation_sealed) {
    return false;
  }
  impl_->installation_sealed = true;
  return true;
}

bool MachineMemory::install_bytes(
    const void* owner, const std::uint32_t virtual_address,
    const std::vector<std::uint8_t>& bytes, cpu::MemoryFault& fault) {
  fault = {};
  if (bytes.empty()) return true;
  std::uint32_t physical_address = 0U;
  if (!resolve_install_range(owner, virtual_address, bytes.size(),
                              physical_address, fault)) {
    return false;
  }
  if (bytes.size() > std::numeric_limits<std::uint32_t>::max()) {
    fault = {cpu::MemoryFaultKind::BusError, virtual_address,
             "installed byte range exceeds the guest address space"};
    return false;
  }
  try {
    impl_->installed_ranges.reserve(impl_->installed_ranges.size() + 1U);
  } catch (const std::exception&) {
    fault = {cpu::MemoryFaultKind::BusError, virtual_address,
             "installed range tracking allocation failed"};
    return false;
  }
  const auto offset = static_cast<std::size_t>(
      physical_address - kMainRamPhysicalBase);
  std::copy(bytes.begin(), bytes.end(), impl_->ram.begin() + offset);
  impl_->installed_ranges.push_back(
      {physical_address, static_cast<std::uint32_t>(bytes.size())});
  return true;
}

bool MachineMemory::resolve_install_range(
    const void* owner, const std::uint32_t virtual_address,
    const std::size_t size,
    std::uint32_t& physical_address, cpu::MemoryFault& fault) const {
  fault = {};
  physical_address = 0U;
  if (owner == nullptr || owner != impl_->installation_owner ||
      impl_->installation_sealed) {
    fault = {cpu::MemoryFaultKind::BusError, virtual_address,
             "caller does not own the open installation context"};
    return false;
  }
  if (size == 0U) return true;
  if (size > std::numeric_limits<std::uint32_t>::max()) {
    fault = {cpu::MemoryFaultKind::BusError, virtual_address,
             "installed byte range exceeds the guest address space"};
    return false;
  }
  const auto guest_size = static_cast<std::uint32_t>(size);
  const auto last =
      static_cast<std::uint64_t>(virtual_address) + guest_size - 1U;
  if (last > std::numeric_limits<std::uint32_t>::max()) {
    fault = {cpu::MemoryFaultKind::AddressError, virtual_address,
             "installed byte range wraps the virtual address space"};
    return false;
  }
  machine::AddressTranslation first{};
  machine::AddressTranslation final{};
  try {
    first = impl_->map.translate(virtual_address,
                                 machine::PrivilegeMode::Kernel);
    final = impl_->map.translate(static_cast<std::uint32_t>(last),
                                 machine::PrivilegeMode::Kernel);
  } catch (const machine::AddressError& error) {
    fault = {cpu::MemoryFaultKind::AddressError, error.address(), error.what()};
    return false;
  }
  if (first.region != machine::PhysicalRegion::MainRam ||
      final.region != machine::PhysicalRegion::MainRam ||
      final.physical_address != first.physical_address + guest_size - 1U) {
    fault = {cpu::MemoryFaultKind::BusError, virtual_address,
             "installed byte range is outside contiguous main RAM"};
    return false;
  }
  physical_address = first.physical_address;
  return true;
}

PostSealModuleResult MachineMemory::admit_post_seal_module(
    cpu::CooperativeScheduler& scheduler,
    cpu::SchedulerQuiescenceReceipt& receipt,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    const PostSealModuleRequest& request, const std::uint32_t entry) {
  const auto reject = [](const PostSealModuleStatus status,
                         const char* detail) -> PostSealModuleResult {
    return {status, detail, {}};
  };
  if (request.module_id.empty() || request.raw_artifact_sha256.empty() ||
      request.relocated_image_digest.empty() ||
      request.machine_profile_digest.empty() || request.segments.empty()) {
    return reject(PostSealModuleStatus::RequestRejected,
                  "post-seal module request has no complete identity or segments");
  }
  if (impl_->installation_owner == nullptr || !impl_->installation_sealed) {
    return reject(PostSealModuleStatus::MemoryNotSealed,
                  "post-seal admission requires a sealed initial installation");
  }
  crypto::Sha256Digest profile_digest;
  profile_digest.bytes = impl_->machine_profile_digest;
  if (request.machine_profile_digest != profile_digest.lower_hex()) {
    return reject(PostSealModuleStatus::RequestRejected,
                  "post-seal module profile identity does not match memory");
  }
  if (impl_->dispatch_owner != nullptr || impl_->lease_outstanding ||
      impl_->lease_retained || impl_->captured_fetch_pending ||
      impl_->capturing_fetch) {
    return reject(PostSealModuleStatus::AuthorityActive,
                  "post-seal admission requires no dispatch, lease, or captured fetch");
  }
  if (impl_->cache_callback_faulted) {
    return reject(PostSealModuleStatus::CacheCallbackFaulted,
                  "a prior LoadCore cache callback faulted");
  }
  if (impl_->next_post_seal_instance ==
          std::numeric_limits<std::uint64_t>::max() ||
      impl_->post_seal_epoch == std::numeric_limits<std::uint64_t>::max()) {
    return reject(PostSealModuleStatus::InstanceExhausted,
                  "post-seal module identity epoch exhausted");
  }
  if (impl_->admission_epoch_exhausted ||
      receipt.memory_epoch_ != impl_->admission_epoch) {
    return reject(PostSealModuleStatus::ReceiptRejected,
                  "memory frontier changed after scheduler receipt issuance");
  }
  if (!scheduler.consume_quiescence_receipt(receipt, *this, main,
                                             media_engine)) {
    return reject(PostSealModuleStatus::ReceiptRejected,
                  "scheduler receipt is stale, reused, or belongs to another memory");
  }

  struct PendingSegment final {
    std::uint32_t physical_address{};
    const std::vector<std::uint8_t>* bytes{};
  };
  try {
    std::vector<PendingSegment> pending;
    pending.reserve(request.segments.size());
    bool entry_covered = false;
    const auto overlaps = [](const std::uint32_t left_address,
                             const std::uint32_t left_size,
                             const std::uint32_t right_address,
                             const std::uint32_t right_size) noexcept {
      const auto left_end = static_cast<std::uint64_t>(left_address) + left_size;
      const auto right_end = static_cast<std::uint64_t>(right_address) + right_size;
      return left_address < right_end && right_address < left_end;
    };
    for (const auto& segment : request.segments) {
      if (segment.bytes.empty() ||
          segment.bytes.size() > std::numeric_limits<std::uint32_t>::max()) {
        return reject(PostSealModuleStatus::RequestRejected,
                      "post-seal module segment is empty or exceeds guest space");
      }
      std::uint32_t physical_address = 0U;
      const auto size = static_cast<std::uint32_t>(segment.bytes.size());
      const auto last = static_cast<std::uint64_t>(segment.virtual_address) +
                        static_cast<std::uint64_t>(size) - 1U;
      bool resolved = last <= std::numeric_limits<std::uint32_t>::max();
      if (resolved) {
        try {
          const auto first = impl_->map.translate(
              segment.virtual_address, machine::PrivilegeMode::Kernel);
          const auto final = impl_->map.translate(
              static_cast<std::uint32_t>(last), machine::PrivilegeMode::Kernel);
          resolved = first.region == machine::PhysicalRegion::MainRam &&
                     final.region == machine::PhysicalRegion::MainRam &&
                     final.physical_address == first.physical_address + size - 1U;
          physical_address = first.physical_address;
        } catch (const machine::AddressError&) {
          resolved = false;
        }
      }
      if (!resolved) {
        return reject(PostSealModuleStatus::RangeRejected,
                      "post-seal module segment has an invalid runtime range");
      }
      if (std::any_of(impl_->installed_ranges.begin(),
                      impl_->installed_ranges.end(),
                      [=](const Impl::InstalledRange& existing) {
                        return overlaps(physical_address, size,
                                        existing.physical_address, existing.size);
                      }) ||
          std::any_of(pending.begin(), pending.end(),
                      [=](const PendingSegment& existing) {
                        return overlaps(physical_address, size,
                                        existing.physical_address,
                                        static_cast<std::uint32_t>(
                                            existing.bytes->size()));
                      })) {
        return reject(PostSealModuleStatus::OverlapRejected,
                      "post-seal module segment overlaps an installed image");
      }
      const auto segment_end = static_cast<std::uint64_t>(segment.virtual_address) +
                               static_cast<std::uint64_t>(size);
      entry_covered = entry_covered ||
                      (entry >= segment.virtual_address &&
                       static_cast<std::uint64_t>(entry) + 4U <= segment_end);
      pending.push_back({physical_address, &segment.bytes});
    }
    if (!entry_covered) {
      return reject(PostSealModuleStatus::RequestRejected,
                    "post-seal module entry is not inside an installed segment");
    }
    std::vector<PostSealModuleSegmentRecord> segment_records;
    segment_records.reserve(pending.size());
    for (std::size_t index = 0U; index < pending.size(); ++index) {
      const auto& segment = pending[index];
      segment_records.push_back(
          {request.segments[index].virtual_address, segment.physical_address,
           static_cast<std::uint32_t>(segment.bytes->size()),
           crypto::sha256(*segment.bytes).lower_hex()});
    }
    PostSealModuleRecord table_record{impl_->next_post_seal_instance,
                                       impl_->post_seal_epoch + 1U,
                                       request.module_id,
                                       request.raw_artifact_sha256,
                                       request.relocated_image_digest,
                                       request.machine_profile_digest,
                                       entry,
                                       std::move(segment_records),
                                       impl_->admission_epoch + 1U,
                                       PostSealModuleExecutionState::Admitted};
    // Materialize every allocation-bearing success value before changing
    // memory.  The reserved table insertion and all later moves are no-throw.
    PostSealModuleRecord result_record = table_record;
    PostSealModuleResult success{PostSealModuleStatus::Admitted, {},
                                 std::move(result_record)};
    impl_->installed_ranges.reserve(impl_->installed_ranges.size() + pending.size());
    impl_->post_seal_modules.reserve(impl_->post_seal_modules.size() + 1U);
    impl_->drain(impl_->main.data);
    Impl::invalidate(impl_->main.data);
    Impl::invalidate(impl_->main.instruction);
    if (impl_->media_engine != nullptr) {
      impl_->drain(impl_->media_engine->data);
      Impl::invalidate(impl_->media_engine->data);
      Impl::invalidate(impl_->media_engine->instruction);
    }
    for (const auto& segment : pending) {
      const auto offset = static_cast<std::size_t>(
          segment.physical_address - kMainRamPhysicalBase);
      std::copy(segment.bytes->begin(), segment.bytes->end(),
                impl_->ram.begin() + offset);
      impl_->installed_ranges.push_back(
          {segment.physical_address,
           static_cast<std::uint32_t>(segment.bytes->size())});
    }
    impl_->post_seal_epoch = table_record.memory_epoch;
    ++impl_->next_post_seal_instance;
    impl_->post_seal_modules.push_back(std::move(table_record));
    impl_->advance_admission_epoch();
    return success;
  } catch (const std::exception&) {
    return reject(PostSealModuleStatus::RequestRejected,
                  "post-seal module preflight allocation failed");
  }
}

std::vector<PostSealModuleRecord> MachineMemory::post_seal_modules() const {
  return impl_->post_seal_modules;
}

PostSealModuleExecutionStatus MachineMemory::authorize_post_seal_module_execution(
    const std::uint64_t instance_id, const std::uint64_t memory_epoch) noexcept {
  const auto found = std::find_if(
      impl_->post_seal_modules.begin(), impl_->post_seal_modules.end(),
      [=](const PostSealModuleRecord& record) {
        return record.instance_id == instance_id && record.memory_epoch == memory_epoch;
      });
  if (found == impl_->post_seal_modules.end()) {
    return PostSealModuleExecutionStatus::IdentityRejected;
  }
  if (found->execution_state != PostSealModuleExecutionState::Admitted) {
    return PostSealModuleExecutionStatus::AlreadyStarted;
  }
  if (impl_->dispatch_owner != nullptr || impl_->lease_outstanding ||
      impl_->lease_retained || impl_->captured_fetch_pending ||
      impl_->capturing_fetch) {
    return PostSealModuleExecutionStatus::AuthorityActive;
  }
  if (impl_->admission_epoch_exhausted ||
      impl_->admission_epoch != found->execution_authority_epoch) {
    return PostSealModuleExecutionStatus::FrontierRejected;
  }
  found->execution_state = PostSealModuleExecutionState::Executing;
  return PostSealModuleExecutionStatus::Authorized;
}

void MachineMemory::finalize_post_seal_module_execution(
    const std::uint64_t instance_id, const std::uint64_t memory_epoch,
    const PostSealModuleExecutionState terminal_state) noexcept {
  const auto found = std::find_if(
      impl_->post_seal_modules.begin(), impl_->post_seal_modules.end(),
      [=](const PostSealModuleRecord& record) {
        return record.instance_id == instance_id && record.memory_epoch == memory_epoch;
      });
  if (found != impl_->post_seal_modules.end() &&
      found->execution_state == PostSealModuleExecutionState::Executing) {
    found->execution_state = terminal_state;
  }
}

void MachineMemory::latch_cache_callback_fault() noexcept {
  impl_->advance_admission_epoch();
  impl_->cache_callback_faulted = true;
}

std::uint64_t MachineMemory::admission_epoch() const noexcept {
  return impl_->admission_epoch;
}

bool MachineMemory::admission_receipts_available() const noexcept {
  return !impl_->admission_epoch_exhausted;
}

bool MachineMemory::device_read(const std::uint32_t physical_address,
                                const std::uint32_t size,
                                std::uint32_t& value,
                                cpu::MemoryFault& fault,
                                const DeviceBusMaster master) const {
  if (impl_->post_ipl_boot_data_window.has_value()) {
    std::uint32_t boot_offset = 0U;
    cpu::MemoryFault preflight_fault{};
    const auto boot_status = impl_->post_ipl_physical_range(
        physical_address, size, boot_offset, preflight_fault);
    if (boot_status == Impl::PostIplWindowRangeStatus::Accepted &&
        !impl_->post_ipl_range_known(boot_offset, size)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "post-IPL boot data window read observes unknown writable scratch bytes"};
      return false;
    }
  }
  impl_->revoke_captured_fetch();
  fault = {};
  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_physical_range(
      physical_address, size, boot_offset, fault);
  if (boot_status == Impl::PostIplWindowRangeStatus::Rejected) return false;
  if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
    if (size > 4U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "device scalar access exceeds four bytes"};
      return false;
    }
    impl_->revoke_dispatch();
    std::uint32_t observed = 0U;
    if (!impl_->post_ipl_read(boot_offset, size, observed)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "post-IPL boot data window read observes unknown writable scratch bytes"};
      return false;
    }
    value = observed;
    return true;
  }
  std::uint32_t canonical = 0U;
  if (!impl_->physical_range(physical_address, size, canonical, fault) ||
      size > 4U) {
    if (size > 4U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "device scalar access exceeds four bytes"};
    }
    return false;
  }
  if (canonical >= kMainRamPhysicalBase &&
      !impl_->qualify_main_ram_device_access(
          canonical, size, master, fault)) {
    return false;
  }
  impl_->revoke_dispatch();
  value = impl_->bus_read(canonical, size);
  return true;
}

bool MachineMemory::device_write(const std::uint32_t physical_address,
                                 const std::uint32_t value,
                                 const std::uint32_t size,
                                 cpu::MemoryFault& fault,
                                 const DeviceBusMaster master) {
  impl_->revoke_captured_fetch();
  fault = {};
  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_physical_range(
      physical_address, size, boot_offset, fault);
  if (boot_status == Impl::PostIplWindowRangeStatus::Rejected) return false;
  if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
    if (size > 4U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "device scalar access exceeds four bytes"};
      return false;
    }
    impl_->revoke_dispatch();
    impl_->post_ipl_write(boot_offset, value, size);
    return true;
  }
  std::uint32_t canonical = 0U;
  if (!impl_->physical_range(physical_address, size, canonical, fault) ||
      size > 4U) {
    if (size > 4U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "device scalar access exceeds four bytes"};
    }
    return false;
  }
  if (canonical >= kMainRamPhysicalBase &&
      !impl_->qualify_main_ram_device_access(
          canonical, size, master, fault)) {
    return false;
  }
  impl_->revoke_dispatch();
  impl_->bus_write(canonical, value, size);
  return true;
}

bool MachineMemory::device_write_bytes(
    const std::uint32_t physical_address,
    const std::vector<std::uint8_t>& bytes, cpu::MemoryFault& fault,
    const DeviceBusMaster master) {
  impl_->revoke_captured_fetch();
  fault = {};
  if (bytes.empty()) return true;
  if (bytes.size() > std::numeric_limits<std::uint32_t>::max()) {
    fault = {cpu::MemoryFaultKind::BusError, physical_address,
             "device byte write is too large"};
    return false;
  }
  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_physical_range(
      physical_address, static_cast<std::uint32_t>(bytes.size()), boot_offset,
      fault);
  if (boot_status == Impl::PostIplWindowRangeStatus::Rejected) return false;
  if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
    impl_->revoke_dispatch();
    auto& backing = impl_->post_ipl_boot_data_window->bytes;
    auto& valid = impl_->post_ipl_boot_data_window->valid;
    std::copy(bytes.begin(), bytes.end(), backing.begin() + boot_offset);
    std::fill(valid.begin() + boot_offset,
              valid.begin() + boot_offset +
                  static_cast<std::ptrdiff_t>(bytes.size()),
              1U);
    return true;
  }
  std::uint32_t canonical = 0U;
  if (!impl_->physical_range(physical_address,
                             static_cast<std::uint32_t>(bytes.size()),
                             canonical,
                             fault)) {
    return false;
  }
  if (canonical >= kMainRamPhysicalBase &&
      !impl_->qualify_main_ram_device_access(
          canonical, static_cast<std::uint32_t>(bytes.size()),
          master, fault)) {
    return false;
  }
  impl_->revoke_dispatch();
  auto& backing = impl_->backing(canonical);
  const auto offset = Impl::backing_offset(canonical);
  std::copy(bytes.begin(), bytes.end(), backing.begin() + offset);
  return true;
}

bool MachineMemory::device_dma_span_supported(
    const std::uint32_t physical_address, const std::uint32_t size,
    cpu::MemoryFault& fault, const DeviceBusMaster master,
    const DeviceDmaSpanKind span_kind) const {
  fault = {};
  const auto begin = static_cast<std::uint64_t>(physical_address);
  const auto end = begin + static_cast<std::uint64_t>(size);
  if (size == 0U || end < begin ||
      end > static_cast<std::uint64_t>(
                std::numeric_limits<std::uint32_t>::max()) + 1U) {
    fault = {cpu::MemoryFaultKind::BusError, physical_address,
             "device DMA span must be a nonzero physical range"};
    return false;
  }

  std::uint32_t boot_offset = 0U;
  const auto boot_status = impl_->post_ipl_physical_range(
      physical_address, size, boot_offset, fault);
  if (boot_status == Impl::PostIplWindowRangeStatus::Accepted) {
    if (span_kind == DeviceDmaSpanKind::Read &&
        !impl_->post_ipl_range_known(boot_offset, size)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "device DMA span covers unknown post-IPL writable scratch bytes"};
      return false;
    }
    return true;
  }
  if (boot_status == Impl::PostIplWindowRangeStatus::Rejected) return false;

  const auto main_begin = static_cast<std::uint64_t>(kMainRamPhysicalBase);
  const auto main_end = main_begin + impl_->ram.size();
  if (begin >= main_begin && end <= main_end) {
    return impl_->qualify_main_ram_device_access(
        physical_address, size, master, fault);
  }
  if (begin < main_end && end > main_begin) {
    fault = {cpu::MemoryFaultKind::BusError, physical_address,
             "device DMA span crosses the Main RAM extent"};
    return false;
  }

  fault = {cpu::MemoryFaultKind::BusError, physical_address,
           "device DMA span is outside admitted physical RAM or post-IPL data"};
  return false;
}

const std::vector<std::uint8_t>& MachineMemory::physical_ram() const noexcept {
  impl_->revoke_captured_fetch();
  return impl_->ram;
}

const std::vector<std::uint8_t>& MachineMemory::physical_vram() const noexcept {
  impl_->revoke_captured_fetch();
  return impl_->vram;
}

CosimMemoryCheckpoint MachineMemory::cosim_checkpoint() const {
  if ((impl_->installation_owner != nullptr && !impl_->installation_sealed) ||
      impl_->dispatch_owner != nullptr || impl_->lease_outstanding ||
      impl_->lease_retained || impl_->captured_fetch_pending ||
      impl_->capturing_fetch) {
    throw std::logic_error(
        "cosim observation requires quiescent authoritative memory");
  }

  CosimMemoryCheckpoint result;
  result.physical_ram = impl_->ram;
  result.physical_vram = impl_->vram;
  result.main_data_cache = serialize_cache(impl_->main.data);
  result.main_instruction_cache = serialize_cache(impl_->main.instruction);
  result.media_engine_present = impl_->media_engine != nullptr;
  if (impl_->media_engine != nullptr) {
    result.media_engine_data_cache =
        serialize_cache(impl_->media_engine->data);
    result.media_engine_instruction_cache =
        serialize_cache(impl_->media_engine->instruction);
  }
  append_u32(result.control_state, 1U);
  result.control_state.insert(result.control_state.end(),
                              impl_->machine_profile_digest.begin(),
                              impl_->machine_profile_digest.end());
  append_u32(result.control_state, impl_->boot_rom_size_bytes);
  append_u8(result.control_state,
            impl_->installation_owner != nullptr ? 1U : 0U);
  append_u8(result.control_state, impl_->installation_sealed ? 1U : 0U);
  append_u8(result.control_state, impl_->runtime_accessed ? 1U : 0U);
  if (impl_->main_index_writeback_invalidate_policy !=
      CacheIndexWritebackInvalidatePolicy::Unsupported) {
    append_u32(result.control_state, 0x43495749U);
    append_u32(result.control_state, 1U);
    append_u32(result.control_state,
               static_cast<std::uint32_t>(
                   impl_->main_index_writeback_invalidate_policy));
  }
  if (impl_->main_create_dirty_policy !=
      CacheCreateDirtyPolicy::Unsupported) {
    append_u32(result.control_state, 0x43434450U);
    append_u32(result.control_state, 1U);
    append_u32(result.control_state,
               static_cast<std::uint32_t>(
                   impl_->main_create_dirty_policy));
  }
  if (impl_->main_data_writeback != CacheDataWritebackPolicy::Unsupported) {
    append_u32(result.control_state, 0x43445750U);
    append_u32(result.control_state, 1U);
    append_u32(result.control_state,
               static_cast<std::uint32_t>(impl_->main_data_writeback));
  }
  if (impl_->main_data_writeback_invalidate !=
      CacheDataWritebackInvalidatePolicy::Unsupported) {
    append_u32(result.control_state, 0x43445749U);
    append_u32(result.control_state, 1U);
    append_u32(result.control_state,
               static_cast<std::uint32_t>(
                   impl_->main_data_writeback_invalidate));
  }
  if (impl_->main_instruction_index_policy !=
      CacheInstructionIndexPolicy::Unsupported) {
    append_u32(result.control_state, 0x43494950U);
    append_u32(result.control_state, 1U);
    append_u32(result.control_state,
               static_cast<std::uint32_t>(
                   impl_->main_instruction_index_policy));
  }
  if (impl_->main_instruction_lru_invalidate_policy !=
      CacheInstructionLruInvalidatePolicy::Unsupported) {
    append_u32(result.control_state, 0x43494c49U);
    append_u32(result.control_state, 1U);
    append_u32(result.control_state,
               static_cast<std::uint32_t>(
                   impl_->main_instruction_lru_invalidate_policy));
  }
  if (impl_->main_instruction_hit_invalidate_policy !=
      CacheInstructionHitInvalidatePolicy::Unsupported) {
    append_u32(result.control_state, 0x43494849U);
    append_u32(result.control_state, 1U);
    append_u32(result.control_state,
               static_cast<std::uint32_t>(
                   impl_->main_instruction_hit_invalidate_policy));
  }
  if (impl_->post_ipl_boot_data_window.has_value()) {
    const auto& window = *impl_->post_ipl_boot_data_window;
    append_u32(result.control_state, 0x57444250U);
    append_u32(result.control_state, 2U);
    append_u32(result.control_state, kPostIplBootDataWindowPhysicalBase);
    append_u32(result.control_state, window.initial_size);
    append_string(result.control_state, window.profile_identity);
    append_string(result.control_state, window.evidence_identity);
    result.control_state.insert(result.control_state.end(),
                                window.initial_bytes_digest.bytes.begin(),
                                window.initial_bytes_digest.bytes.end());
    if (window.writable_scratch.has_value()) {
      const auto& scratch = *window.writable_scratch;
      append_u32(result.control_state, 1U);
      append_u32(result.control_state, scratch.offset);
      append_u32(result.control_state, scratch.size);
      append_string(result.control_state, scratch.profile_identity);
      append_string(result.control_state, scratch.evidence_identity);
    } else {
      append_u32(result.control_state, 0U);
    }
    append_u32(result.control_state,
               static_cast<std::uint32_t>(window.bytes.size()));
    result.control_state.insert(result.control_state.end(),
                                window.bytes.begin(), window.bytes.end());
    result.control_state.insert(result.control_state.end(),
                                window.valid.begin(), window.valid.end());
  }
  if (impl_->mmio != nullptr) {
    const auto devices = impl_->mmio->checkpoint();
    if (devices.empty() || devices.size() > UINT32_MAX) {
      throw std::logic_error("MMIO checkpoint lacks bounded device identity");
    }
    append_u32(result.control_state, 0x4f494d4dU);
    append_u32(result.control_state, static_cast<std::uint32_t>(devices.size()));
    result.control_state.insert(result.control_state.end(), devices.begin(),
                                devices.end());
  }

  result.physical_ram_digest =
      domain_digest("psprecomp.cosim.ram.v1", result.physical_ram);
  result.physical_vram_digest =
      domain_digest("psprecomp.cosim.vram.v1", result.physical_vram);
  result.main_data_cache_digest = domain_digest(
      "psprecomp.cosim.main-dcache.v1", result.main_data_cache);
  result.main_instruction_cache_digest = domain_digest(
      "psprecomp.cosim.main-icache.v1", result.main_instruction_cache);
  result.media_engine_data_cache_digest = domain_digest(
      "psprecomp.cosim.me-dcache.v1", result.media_engine_data_cache);
  result.media_engine_instruction_cache_digest = domain_digest(
      "psprecomp.cosim.me-icache.v1",
      result.media_engine_instruction_cache);
  result.control_state_digest = domain_digest(
      "psprecomp.cosim.memory-control.v1", result.control_state);

  crypto::Sha256 aggregate;
  static constexpr char kDomain[] = "psprecomp.cosim.memory.v1";
  aggregate.update(reinterpret_cast<const std::uint8_t*>(kDomain),
                   sizeof(kDomain) - 1U);
  const std::uint8_t present = result.media_engine_present ? 1U : 0U;
  aggregate.update(&present, 1U);
  for (const auto* digest :
       {&result.physical_ram_digest, &result.physical_vram_digest,
        &result.main_data_cache_digest,
        &result.main_instruction_cache_digest,
        &result.media_engine_data_cache_digest,
        &result.media_engine_instruction_cache_digest,
        &result.control_state_digest}) {
    aggregate.update(digest->bytes.data(), digest->bytes.size());
  }
  result.aggregate_digest = aggregate.finish();
  return result;
}

std::uint64_t MachineMemory::drain_and_snapshot() {
  impl_->revoke_captured_fetch();
  if (impl_->installation_owner != nullptr && !impl_->installation_sealed) {
    throw std::logic_error(
        "snapshot precedes LoadCore installation seal");
  }
  impl_->revoke_dispatch();
  impl_->runtime_accessed = true;
  impl_->drain(impl_->main.data);
  if (impl_->media_engine != nullptr) {
    impl_->drain(impl_->media_engine->data);
  }
  Impl::invalidate(impl_->main.data);
  Impl::invalidate(impl_->main.instruction);
  if (impl_->media_engine != nullptr) {
    Impl::invalidate(impl_->media_engine->data);
    Impl::invalidate(impl_->media_engine->instruction);
  }
  std::uint64_t digest = 1469598103934665603ULL;
  const auto mix_byte = [&digest](const std::uint8_t byte) {
    digest ^= byte;
    digest *= 1099511628211ULL;
  };
  const auto mix_u64 = [&mix_byte](std::uint64_t value) {
    for (std::uint32_t byte = 0U; byte < 8U; ++byte) {
      mix_byte(static_cast<std::uint8_t>(value));
      value >>= 8U;
    }
  };
  constexpr std::uint64_t kMainRamDomain = UINT64_C(0x6d61696e72616d31);
  constexpr std::uint64_t kVramDomain = UINT64_C(0x7672616d30316731);
  constexpr std::uint64_t kPostIplBootDataDomain =
      UINT64_C(0x706f737469706c31);
  mix_u64(kMainRamDomain);
  mix_u64(impl_->ram.size());
  for (const auto byte : impl_->ram) {
    mix_byte(byte);
  }
  mix_u64(kVramDomain);
  mix_u64(impl_->vram.size());
  for (const auto byte : impl_->vram) {
    mix_byte(byte);
  }
  mix_u64(kPostIplBootDataDomain);
  if (impl_->post_ipl_boot_data_window.has_value()) {
    const auto& window = *impl_->post_ipl_boot_data_window;
    mix_u64(window.initial_size);
    if (window.writable_scratch.has_value()) {
      mix_u64(1U);
      mix_u64(window.writable_scratch->offset);
      mix_u64(window.writable_scratch->size);
      for (const auto byte : window.writable_scratch->profile_identity) {
        mix_byte(static_cast<std::uint8_t>(byte));
      }
      mix_byte(0U);
      for (const auto byte : window.writable_scratch->evidence_identity) {
        mix_byte(static_cast<std::uint8_t>(byte));
      }
      mix_byte(0U);
    } else {
      mix_u64(0U);
    }
    mix_u64(window.bytes.size());
    for (const auto byte : window.bytes) {
      mix_byte(byte);
    }
    for (const auto byte : window.valid) {
      mix_byte(byte);
    }
  } else {
    mix_u64(0U);
  }
  return digest;
}

}  // namespace psprecomp::memory
