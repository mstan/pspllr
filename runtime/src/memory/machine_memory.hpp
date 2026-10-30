#pragma once

#include "address_map.hpp"
#include "interpreter.hpp"
#include "mmio_device.hpp"
#include "sha256.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace psprecomp::cpu {
class CooperativeScheduler;
class SchedulerQuiescenceReceipt;
struct CpuState;
}

namespace psprecomp::memory {
class MachineMemory;
}

namespace psprecomp::loadcore {
struct DynamicPrxAdmissionResult;
[[nodiscard]] DynamicPrxAdmissionResult admit_lifecycle_prx(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    cpu::SchedulerQuiescenceReceipt& receipt, const std::string& artifact_path);
[[nodiscard]] DynamicPrxAdmissionResult admit_framebuffer_blit_prx(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    cpu::SchedulerQuiescenceReceipt& receipt, const std::string& artifact_path);

// This complete declaration deliberately precedes MachineMemory's friend
// declaration. A third-party TU therefore cannot supply a different friend
// class with authority to transition a post-seal module record.
enum class LifecycleExecutionStatus : std::uint8_t {
  Returned,
  AuthorizationRejected,
  QuiescenceRejected,
  BudgetRejected,
  CpuFault,
  SchedulerRejected,
  SentinelRejected,
  AlreadyStarted,
};

struct LifecycleExecutionReport final {
  LifecycleExecutionStatus status{LifecycleExecutionStatus::AuthorizationRejected};
  std::size_t retired_instructions{};
  cpu::CpuState main{cpu::CoreId::Main};
  std::string memory_digest;
  std::string detail;
};

class LifecycleExecutionSession final {
 public:
  LifecycleExecutionSession(memory::MachineMemory& memory,
                            cpu::CooperativeScheduler& scheduler,
                            cpu::Interpreter& interpreter);

  [[nodiscard]] LifecycleExecutionReport start(
      std::uint64_t instance_id, std::uint64_t memory_epoch,
      std::size_t exact_instruction_budget);

 private:
  memory::MachineMemory& memory_;
  cpu::CooperativeScheduler& scheduler_;
  cpu::Interpreter& interpreter_;
  cpu::CpuState main_{cpu::CoreId::Main};
  cpu::CpuState media_engine_{cpu::CoreId::MediaEngine};
};

enum class FramebufferExecutionStatus : std::uint8_t {
  BoundaryReached,
  AuthorizationRejected,
  QuiescenceRejected,
  BudgetRejected,
  CpuFault,
  SchedulerRejected,
  AlreadyStarted,
};

struct FramebufferExecutionReport final {
  FramebufferExecutionStatus status{FramebufferExecutionStatus::AuthorizationRejected};
  std::size_t retired_instructions{};
  cpu::CpuState main{cpu::CoreId::Main};
  std::string checkpoint_digest;
  std::string detail;
};

class FramebufferExecutionSession final {
 public:
  FramebufferExecutionSession(memory::MachineMemory& memory,
                              cpu::CooperativeScheduler& scheduler,
                              cpu::Interpreter& interpreter);
  [[nodiscard]] FramebufferExecutionReport start(std::uint64_t instance_id,
                                                  std::uint64_t memory_epoch);
 private:
  memory::MachineMemory& memory_;
  cpu::CooperativeScheduler& scheduler_;
  cpu::Interpreter& interpreter_;
  cpu::CpuState main_{cpu::CoreId::Main};
  cpu::CpuState media_engine_{cpu::CoreId::MediaEngine};
};
}

namespace psprecomp::memory {

constexpr std::uint32_t kMainRamPhysicalBase = 0x08000000U;
constexpr std::uint32_t kVramPhysicalBase = 0x04000000U;
constexpr std::uint32_t kVramSizeBytes = 2U * 1024U * 1024U;
constexpr std::uint32_t kVramLinearMirrorPhysicalBase = 0x04400000U;
constexpr std::uint32_t kPostIplBootDataWindowPhysicalBase = 0x1FC00000U;
constexpr std::uint32_t kPostIplBootDataWindowMinimumReachedExtent = 0x400U;
constexpr std::uint32_t kPostIplBootDataWindowMaximumExtent = 4U * 1024U * 1024U;
constexpr std::uint32_t kPostIplMemlmdA00ScratchOffset = 0xA00U;
constexpr std::uint32_t kPostIplMemlmdA00ScratchSize = 0x164U;

struct PostIplBootDataScratchRangeConfig final {
  std::uint32_t offset{};
  std::uint32_t size{};
  std::string profile_identity;
  std::string evidence_identity;
};

struct PostIplBootDataWindowConfig final {
  PostIplBootDataWindowConfig() = default;
  PostIplBootDataWindowConfig(
      std::vector<std::uint8_t> initial_bytes_in,
      std::string profile_identity_in, std::string evidence_identity_in,
      std::optional<PostIplBootDataScratchRangeConfig> writable_scratch_in =
          std::nullopt)
      : initial_bytes(std::move(initial_bytes_in)),
        profile_identity(std::move(profile_identity_in)),
        evidence_identity(std::move(evidence_identity_in)),
        writable_scratch(std::move(writable_scratch_in)) {}

  std::vector<std::uint8_t> initial_bytes;
  std::string profile_identity;
  std::string evidence_identity;
  std::optional<PostIplBootDataScratchRangeConfig> writable_scratch;
};

struct CacheGeometry final {
  std::size_t line_size{64U};
  std::size_t set_count{128U};
  std::size_t way_count{2U};
};

enum class CacheIndexWritebackInvalidatePolicy : std::uint8_t {
  Unsupported,
  OldestValidResident01g,
};

enum class CacheCreateDirtyPolicy : std::uint8_t {
  Unsupported,
  RetainSelectedLine01g,
  // Source-backed cached KU0/K0 alias model, distinct from measured K0 rows.
  // Uses the same physical line operation and requires explicit Config480.
  RetainSelectedLineCachedAliases01g,
};

enum class CacheDataWritebackPolicy : std::uint8_t {
  Unsupported,
  ContainingLine01g,
};

enum class CacheDataWritebackInvalidatePolicy : std::uint8_t {
  Unsupported,
  ContainingLine01g,
  // Adds the separately measured HW-CACHE1B-BFC-001 operand class: a CACHE
  // 0x1B whose containing line lies wholly inside the staged memlmd A00
  // boot-data scratch is admitted as a checked miss that touches nothing.
  ContainingLine01gWithBootDataScratchMiss,
  // Inherits the A00 checked-miss class and additionally admits the six
  // K1 BootRom lines containing the source-backed memlmd buffers at 0x280-
  // 0x30f and 0x340-0x3f3, provided each line is wholly inside the staged
  // initial boot-data window.
  ContainingLine01gWithMemlmdBuffersMiss,
  // Additionally admits the containing line of the declared A00 scratch tail
  // as a checked miss. The operand must still name a scratch byte; no backing
  // or mapping is supplied for the bytes beyond that range in the same line.
  ContainingLine01gWithMemlmdScratchTailMiss,
};

enum class CacheInstructionIndexPolicy : std::uint8_t {
  Unsupported,
  ZeroTagIndex01g,
};

enum class CacheInstructionLruInvalidatePolicy : std::uint8_t {
  Unsupported,
  OldestValidResident01g,
};

enum class CacheInstructionHitInvalidatePolicy : std::uint8_t {
  Unsupported,
  ContainingLine01g,
  MeasuredContainingOffsets01g,
  // Same measured offsets and cache effects, with enabled-latch admission
  // inferred from the firmware's short range helper. The latch must be valid
  // and agree with Status.IE. This does not qualify interrupt delivery/timing.
  SourceEnabledLatchContainingOffsets01g,
};

struct CacheProfile final {
  CacheGeometry main_cpu{};
  CacheGeometry media_engine{};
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
};

struct PostSealModuleSegment final {
  std::uint32_t virtual_address{};
  std::vector<std::uint8_t> bytes;
};

class PostSealModuleRequest final {
 private:
  std::string module_id;
  std::string raw_artifact_sha256;
  std::string relocated_image_digest;
  std::string machine_profile_digest;
  std::vector<PostSealModuleSegment> segments;

  friend class MachineMemory;
  friend loadcore::DynamicPrxAdmissionResult loadcore::admit_lifecycle_prx(
      ::psprecomp::memory::MachineMemory&, cpu::CooperativeScheduler&, const cpu::CpuState&,
      const cpu::CpuState&, cpu::SchedulerQuiescenceReceipt&, const std::string&);
  friend loadcore::DynamicPrxAdmissionResult loadcore::admit_framebuffer_blit_prx(
      ::psprecomp::memory::MachineMemory&, cpu::CooperativeScheduler&, const cpu::CpuState&,
      const cpu::CpuState&, cpu::SchedulerQuiescenceReceipt&, const std::string&);
};

struct PostSealModuleSegmentRecord final {
  std::uint32_t virtual_address{};
  std::uint32_t physical_address{};
  std::uint32_t size{};
  std::string sha256;
};

enum class PostSealModuleExecutionState : std::uint8_t {
  Admitted,
  Executing,
  Returned,
  BoundaryReached,
  Faulted,
};

struct PostSealModuleRecord final {
  std::uint64_t instance_id{};
  std::uint64_t memory_epoch{};
  std::string module_id;
  std::string raw_artifact_sha256;
  std::string relocated_image_digest;
  std::string machine_profile_digest;
  std::uint32_t entry{};
  std::vector<PostSealModuleSegmentRecord> segments;
  // The admission frontier immediately after installation. An execution
  // attempt must consume this exact frontier before any runtime fetch can
  // observe an admitted post-seal image.
  std::uint64_t execution_authority_epoch{};
  PostSealModuleExecutionState execution_state{PostSealModuleExecutionState::Admitted};
};

enum class PostSealModuleExecutionStatus : std::uint8_t {
  Authorized,
  IdentityRejected,
  FrontierRejected,
  AuthorityActive,
  AlreadyStarted,
};

enum class PostSealModuleStatus : std::uint8_t {
  Admitted,
  ReceiptRejected,
  MemoryNotSealed,
  AuthorityActive,
  CacheCallbackFaulted,
  RequestRejected,
  RangeRejected,
  OverlapRejected,
  InstanceExhausted,
};

struct PostSealModuleResult final {
  PostSealModuleStatus status{PostSealModuleStatus::ReceiptRejected};
  std::string detail;
  PostSealModuleRecord instance;

  [[nodiscard]] bool admitted() const noexcept {
    return status == PostSealModuleStatus::Admitted;
  }
};

// Owned, canonical, read-only observation used by interpreter/compiled cosim.
// The byte vectors make a strong-digest mismatch inspectable without touching
// the live memory object. Cache vectors include geometry, clocks, generations,
// tags, ages, validity/dirty state, and every line byte.
struct CosimMemoryCheckpoint final {
  crypto::Sha256Digest aggregate_digest;
  crypto::Sha256Digest physical_ram_digest;
  crypto::Sha256Digest physical_vram_digest;
  crypto::Sha256Digest main_data_cache_digest;
  crypto::Sha256Digest main_instruction_cache_digest;
  crypto::Sha256Digest media_engine_data_cache_digest;
  crypto::Sha256Digest media_engine_instruction_cache_digest;
  crypto::Sha256Digest control_state_digest;
  std::vector<std::uint8_t> physical_ram;
  std::vector<std::uint8_t> physical_vram;
  std::vector<std::uint8_t> main_data_cache;
  std::vector<std::uint8_t> main_instruction_cache;
  std::vector<std::uint8_t> media_engine_data_cache;
  std::vector<std::uint8_t> media_engine_instruction_cache;
  std::vector<std::uint8_t> control_state;
  bool media_engine_present{};
};

[[nodiscard]] bool operator==(const CosimMemoryCheckpoint& left,
                              const CosimMemoryCheckpoint& right) noexcept;
[[nodiscard]] bool operator!=(const CosimMemoryCheckpoint& left,
                              const CosimMemoryCheckpoint& right) noexcept;

enum class CacheOperation : std::uint8_t {
  DataWriteback,
  DataInvalidate,
  DataWritebackInvalidate,
  InstructionInvalidate,
};

enum class DeviceDmaSpanKind : std::uint8_t { Read, Write };

enum class CpuReadKind : std::uint8_t { Data, Instruction };

class MachineMemory final : public cpu::Memory {
 public:
  explicit MachineMemory(machine::MachineProfile profile,
                         CacheProfile cache_profile = {},
                         std::unique_ptr<MmioDevice> mmio = nullptr);
  MachineMemory(machine::MachineProfile profile, CacheProfile cache_profile,
                PostIplBootDataWindowConfig boot_data_window,
                std::unique_ptr<MmioDevice> mmio);
  ~MachineMemory() override;

  MachineMemory(const MachineMemory&) = delete;
  MachineMemory& operator=(const MachineMemory&) = delete;
  MachineMemory(MachineMemory&&) = delete;
  MachineMemory& operator=(MachineMemory&&) = delete;

  [[nodiscard]] std::optional<std::uint32_t> cached_main_ram_span_offset(
      const cpu::CpuState& state, std::uint32_t address,
      std::uint32_t size) const noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus begin_dispatch(
      const void* owner, std::uint64_t invocation_generation,
      const cpu::CpuState& state,
      cpu::MemoryDispatchToken& token) noexcept override;
  [[nodiscard]] bool dispatch_active(
      const void* owner, const cpu::MemoryDispatchToken& token,
      const cpu::CpuState& state) const noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus release_dispatch(
      const void* owner,
      const cpu::MemoryDispatchToken& token) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus acquire_cached_store_lease(
      const cpu::MemoryDispatchToken& token, const cpu::CpuState& state,
      std::uint32_t address, std::uint32_t size,
      cpu::CachedStoreLease& lease) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus commit_cached_store_lease(
      const cpu::MemoryDispatchToken& token,
      const cpu::CachedStoreLease& lease,
      std::uint32_t value) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus acquire_cached_load_lease(
      const cpu::MemoryDispatchToken& token, const cpu::CpuState& state,
      std::uint32_t address, std::uint32_t size,
      cpu::CachedLoadLease& lease) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus read_cached_load_lease(
      const cpu::MemoryDispatchToken& token,
      const cpu::CachedLoadLease& lease,
      std::uint32_t& value) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus capture_compiled_fetch(
      const void* owner, const cpu::MemoryDispatchToken& token,
      const cpu::CpuState& state, std::uint32_t address,
      cpu::CapturedFetchTicket& ticket, bool& fetched,
      std::uint32_t& value, cpu::MemoryFault& fault) override;
  [[nodiscard]] cpu::MemoryCapabilityStatus accept_captured_fetch(
      const void* owner, const cpu::MemoryDispatchToken& token,
      const cpu::CapturedFetchTicket& ticket, const cpu::CpuState& state,
      std::uint32_t address,
      cpu::CapturedFetchOutcome& outcome) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus abandon_captured_fetch(
      const void* owner,
      const cpu::CapturedFetchTicket& ticket) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus dispatch_barrier(
      cpu::MemoryBarrierReason reason) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus execute_cache_instruction(
      const cpu::CpuState& state, std::uint32_t selector,
      std::uint32_t effective_address, cpu::MemoryFault& fault) override;
  [[nodiscard]] bool preflight_local_llsc(
      const cpu::CpuState& state, std::uint32_t address,
      cpu::MemoryFault& fault) override;
  bool fetch_u32(const cpu::CpuState& state, std::uint32_t address,
                 std::uint32_t& value, cpu::MemoryFault& fault) override;
  bool load(const cpu::CpuState& state, std::uint32_t address,
            std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override;
  bool store(const cpu::CpuState& state, std::uint32_t address,
             std::uint32_t value, std::uint32_t size,
             cpu::MemoryFault& fault) override;
  bool load_u32x4(const cpu::CpuState& state, std::uint32_t address,
                  std::array<std::uint32_t, 4>& values,
                  cpu::MemoryFault& fault) override;
  bool store_u32x4(const cpu::CpuState& state, std::uint32_t address,
                   const std::array<std::uint32_t, 4>& values,
                   cpu::MemoryFault& fault) override;
  bool load_u32x4_masked(
      const cpu::CpuState& state, std::uint32_t aligned_address,
      std::uint8_t word_mask, std::array<std::uint32_t, 4>& values,
      cpu::MemoryFault& fault) override;
  bool store_u32x4_masked(
      const cpu::CpuState& state, std::uint32_t aligned_address,
      std::uint8_t word_mask,
      const std::array<std::uint32_t, 4>& values,
      cpu::MemoryFault& fault) override;

  bool cpu_read(const cpu::CpuState& state, CpuReadKind kind,
                std::uint32_t virtual_address, std::uint32_t size,
                std::uint32_t& value, cpu::MemoryFault& fault);
  bool cpu_write(const cpu::CpuState& state, std::uint32_t virtual_address,
                 std::uint32_t value, std::uint32_t size,
                 cpu::MemoryFault& fault);
  bool cache_operation(const cpu::CpuState& state, CacheOperation operation,
                       std::uint32_t virtual_address, std::uint32_t size,
                       cpu::MemoryFault& fault);
  bool cache_all(const cpu::CpuState& state, CacheOperation operation,
                 cpu::MemoryFault& fault);

  // Installs an already-relocated image before it becomes executable. The
  // address is translated as kernel virtual memory and the copy is atomic with
  // respect to range validation. Callers must attach before CPU access.
  bool claim_installation(const void* owner) noexcept;
  void abandon_installation(const void* owner) noexcept;
  bool seal_installation(const void* owner) noexcept;
  bool install_bytes(const void* owner, std::uint32_t virtual_address,
                     const std::vector<std::uint8_t>& bytes,
                     cpu::MemoryFault& fault);
  bool resolve_install_range(const void* owner,
                             std::uint32_t virtual_address, std::size_t size,
                             std::uint32_t& physical_address,
                              cpu::MemoryFault& fault) const;

  // The sole post-seal mutation route. It first consumes an opaque receipt
  // minted by the exact scheduler, then validates every range and authority
  // condition before changing bytes, caches, or the module-instance table.
  [[nodiscard]] PostSealModuleResult admit_post_seal_module(
      cpu::CooperativeScheduler& scheduler,
      cpu::SchedulerQuiescenceReceipt& receipt,
      const cpu::CpuState& main, const cpu::CpuState& media_engine,
      const PostSealModuleRequest& request, std::uint32_t entry);
  [[nodiscard]] std::vector<PostSealModuleRecord> post_seal_modules() const;
  void latch_cache_callback_fault() noexcept;
  [[nodiscard]] std::uint64_t admission_epoch() const noexcept;
  [[nodiscard]] bool admission_receipts_available() const noexcept;

  bool device_read(std::uint32_t physical_address, std::uint32_t size,
                   std::uint32_t& value, cpu::MemoryFault& fault,
                   DeviceBusMaster master = DeviceBusMaster::Generic) const;
  bool device_write(std::uint32_t physical_address, std::uint32_t value,
                    std::uint32_t size, cpu::MemoryFault& fault,
                    DeviceBusMaster master = DeviceBusMaster::Generic);
  bool device_write_bytes(std::uint32_t physical_address,
                          const std::vector<std::uint8_t>& bytes,
                          cpu::MemoryFault& fault,
                          DeviceBusMaster master = DeviceBusMaster::Generic);
  // Non-mutating preflight for the qualified device DMA domains: Main RAM and
  // explicit post-IPL data. VRAM, MMIO and CPU aliases are outside this scope.
  [[nodiscard]] bool device_dma_span_supported(
      std::uint32_t physical_address, std::uint32_t size,
      cpu::MemoryFault& fault,
      DeviceBusMaster master = DeviceBusMaster::Generic,
      DeviceDmaSpanKind span_kind = DeviceDmaSpanKind::Read) const;

  [[nodiscard]] const std::vector<std::uint8_t>& physical_ram() const noexcept;
  [[nodiscard]] const std::vector<std::uint8_t>& physical_vram() const noexcept;
  // Observation is deliberately non-destructive. It rejects an open install,
  // dispatch, store lease, or captured fetch instead of revoking authority.
  // Immutable profile identity plus quiescent installation/runtime flags are
  // included because they affect future translation and access. Dispatch
  // epochs and capability nonces are excluded: the compiled engine alone
  // advances them and no guest operation observes them.
  [[nodiscard]] CosimMemoryCheckpoint cosim_checkpoint() const;
  std::uint64_t drain_and_snapshot();

 private:
  // The exact, complete LifecycleExecutionSession declaration above is the
  // only authority allowed to consume/finalize a module execution transition.
  // Inspection returns copied records, never this mutation authority.
  [[nodiscard]] PostSealModuleExecutionStatus authorize_post_seal_module_execution(
      std::uint64_t instance_id, std::uint64_t memory_epoch) noexcept;
  void finalize_post_seal_module_execution(
      std::uint64_t instance_id, std::uint64_t memory_epoch,
      PostSealModuleExecutionState terminal_state) noexcept;
  friend class ::psprecomp::loadcore::LifecycleExecutionSession;
  friend class ::psprecomp::loadcore::FramebufferExecutionSession;

  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace psprecomp::memory
