#pragma once

#include "aes128.hpp"
#include "interpreter.hpp"
#include "kirk_personalization.hpp"
#include "machine_memory.hpp"
#include "mmio_device.hpp"
#include "scheduler.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace psprecomp::devices {

constexpr std::uint32_t kKirkMmioPhysicalBase = 0x1de00000U;
constexpr std::uint32_t kKirkCommand8CompleteEventKind = 0x4b433038U;

struct KirkDeviceConfig final {
  crypto::AesBlock mesh1{};
  crypto::AesBlock mesh2{};
  std::string mesh_identity;
  std::uint64_t command8_latency_cycles{};
  std::string timing_evidence;
  bool cpu_interface_initialized{};
  std::string initialization_evidence;
};

struct KirkCommand8TransactionReport final {
  std::uint64_t transaction_id{};
  std::uint64_t deadline{};
  std::uint32_t source{};
  std::uint32_t destination{};
  std::uint32_t input_size{};
  std::uint32_t output_size{};
  std::string input_sha256;
  std::string output_sha256;
  std::string mesh_identity;
  std::string mesh_digest;
};

struct KirkDeviceDiagnosticState final {
  bool bound{};
  bool fatal_model_error{};
  std::uint32_t fatal_model_error_code{};
  std::uint32_t status_pattern{};
  bool result_valid{};
  std::uint32_t result{};
  bool pending{};
  std::uint64_t pending_transaction_id{};
  std::uint64_t pending_deadline{};
  std::uint32_t pending_source{};
  std::uint32_t pending_destination{};
};

// Narrow physical model of the reached 6.61 reboot KIRK command-8 MMIO
// transaction only. uOFW maps CPU-visible registers as start 0x0c, command
// 0x10, result 0x14, status/phase pattern 0x1c, ack 0x28, source 0x2c, and
// destination 0x30. Reboot writes command 8, source, destination, then start=1;
// on the normal path it waits for status bit 0, reads result, and acknowledges
// by writing the observed status to 0x28. The positive latency is an explicit
// functional scheduling assumption, not a measured hardware timing claim.
class KirkDevice final : public memory::MmioDevice, public cpu::SchedulerHooks {
 public:
  explicit KirkDevice(KirkDeviceConfig config, cpu::CooperativeScheduler& scheduler);

  void bind_memory(memory::MachineMemory& memory) override;

  [[nodiscard]] const KirkDeviceConfig& config() const noexcept;
  [[nodiscard]] const std::string& mesh_digest() const noexcept;
  [[nodiscard]] KirkDeviceDiagnosticState diagnostic_state() const noexcept;
  [[nodiscard]] std::optional<KirkCommand8TransactionReport>
  last_completed_command8() const;

  bool read(const cpu::CpuState& state, std::uint32_t physical_address,
            std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override;
  bool write(const cpu::CpuState& state, std::uint32_t physical_address,
             std::uint32_t size, std::uint32_t value,
             cpu::MemoryFault& fault) override;
  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override;

  [[nodiscard]] bool before_barrier(cpu::BarrierReason reason,
                                    cpu::CoreId from, cpu::CoreId to,
                                    std::uint64_t cycle) noexcept override;
  [[nodiscard]] bool before_event_delivery(
      const cpu::ScheduledEvent& event) noexcept override;
  void deliver_event(const cpu::ScheduledEvent& event, cpu::CpuState& main,
                     cpu::CpuState& media_engine) noexcept override;

 private:
  struct PendingCommand8 final {
    std::uint64_t transaction_id{};
    std::uint64_t deadline{};
    std::uint32_t source{};
    std::uint32_t destination{};
    std::vector<std::uint8_t> input;
    std::vector<std::uint8_t> output;
  };

  [[nodiscard]] bool reject(std::uint32_t physical_address,
                            const char* message,
                            cpu::MemoryFault& fault) const noexcept;
  [[nodiscard]] bool can_accept_programming_write(
      std::uint32_t physical_address, cpu::MemoryFault& fault) const noexcept;
  [[nodiscard]] bool read_physical_bytes(std::uint32_t physical_address,
                                         std::uint32_t size,
                                         std::vector<std::uint8_t>& bytes,
                                         cpu::MemoryFault& fault) const;
  [[nodiscard]] bool main_ram_range(std::uint32_t physical_address,
                                    std::uint32_t size) const noexcept;
  [[nodiscard]] bool start_command8(const cpu::CpuState& state,
                                    cpu::MemoryFault& fault);
  void complete_command8() noexcept;

  KirkDeviceConfig config_;
  cpu::CooperativeScheduler& scheduler_;
  memory::MachineMemory* memory_{};
  std::string mesh_digest_;
  std::uint32_t command_{};
  std::uint32_t source_{};
  std::uint32_t destination_{};
  bool command_valid_{};
  bool source_valid_{};
  bool destination_valid_{};
  std::uint32_t result_{};
  bool result_valid_{};
  std::uint32_t status_pattern_{};
  bool fatal_model_error_{};
  std::uint32_t fatal_model_error_code_{};
  std::uint64_t next_transaction_id_{1U};
  std::optional<PendingCommand8> pending_;
  std::optional<KirkCommand8TransactionReport> last_completed_;
};

}  // namespace psprecomp::devices
