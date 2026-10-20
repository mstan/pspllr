#pragma once

#include <psprecomp/guest_memory.hpp>

#include "../native_services/native_services.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace psprecomp {

struct RuntimeExecutionContextToken final {
  std::uint64_t value{};
};

inline RuntimeExecutionContextToken capture_runtime_execution_context() noexcept {
  return {};
}

inline bool runtime_execution_context_matches(
    RuntimeExecutionContextToken) noexcept {
  return true;
}

// This standalone bridge has one execution context and no scheduler.  Keep
// the generated observer inputs immutable so generated code cannot silently
// request a context switch or observer side effect that this bridge cannot
// model.
inline constexpr bool g_runtime_chain_observers_active = false;
inline constexpr std::uint64_t g_runtime_starvation_interval_fast = 0U;
inline constexpr std::uint64_t g_runtime_thread_switch_generation_fast = 0U;

class Runtime final {
 public:
  using RecompiledFunction = void (*)(Runtime&, AllegrexContext&);
  using RecompiledEntryFunction =
      void (*)(Runtime&, AllegrexContext&, std::uint16_t,
               GuestMemory::AotFastView&);

  explicit Runtime(std::uint32_t heap_begin = 0x09000000U,
                   std::uint32_t heap_size = 0x00f00000U)
      : memory_(32U * 1024U * 1024U),
        shadow_(cpu::CoreId::Main, 0U, cpu::EntryContext::PspProcess),
        guest_memory_(memory_, shadow_), services_(heap_begin, heap_size) {
    // The generated smoke enters as a PSP user process.  Keep privileged
    // service checks active instead of inheriting CpuState's kernel default.
    shadow_.set_base_privilege(cpu::PrivilegeMode::User);
  }

  [[nodiscard]] GuestMemory& memory() noexcept { return guest_memory_; }
  [[nodiscard]] const GuestMemory& memory() const noexcept {
    return guest_memory_;
  }

  void register_function(const std::uint32_t address,
                         const RecompiledFunction function,
                         std::string) {
    functions_[address] = function;
  }

  void register_generated_unit(const std::uint32_t unit_id,
                               const std::uint32_t start,
                               const std::uint32_t size,
                               const RecompiledFunction function,
                               const RecompiledEntryFunction entry) {
    if (function == nullptr || entry == nullptr || size == 0U ||
        start > 0xffffffffU - (size - 1U)) {
      stop("invalid generated-unit metadata");
      return;
    }
    const GeneratedUnit metadata{start, size, function, entry};
    const auto found = generated_units_.find(unit_id);
    if (found != generated_units_.end() &&
        (found->second.start != metadata.start ||
         found->second.size != metadata.size ||
         found->second.function != metadata.function ||
         found->second.entry != metadata.entry)) {
      stop("conflicting generated-unit metadata");
      return;
    }
    generated_units_[unit_id] = metadata;
  }

  [[nodiscard]] bool stopped() const noexcept { return stopped_; }
  [[nodiscard]] const std::string& stop_reason() const noexcept {
    return stop_reason_;
  }
  void stop(std::string reason) {
    stopped_ = true;
    stop_reason_ = std::move(reason);
  }
  void unsupported(const std::uint32_t pc, const std::uint32_t,
                  const std::string& reason) {
    stop("unsupported at " + hex(pc) + ": " + reason);
  }

  void invoke_import_cached(const std::uint32_t, const std::string_view library,
                            const std::uint32_t nid, AllegrexContext& context) {
    invoke_import(library, nid, context);
  }

  void invoke_import(const std::string_view library, const std::uint32_t nid,
                     AllegrexContext& context) {
    copy_to_shadow(context);
    const auto result = services_.dispatch(
        {std::string(library), nid}, shadow_, memory_);
    if (result.status != runtime::NativeServiceStatus::Completed) {
      stop(result.status == runtime::NativeServiceStatus::Unsupported
               ? "unsupported native service " + std::string(library) + ":" +
                     hex(nid) + ": " + result.detail
               : "invalid native service caller " + result.detail);
      return;
    }
    // NativeServices documents v0/v1 and the continuation PC as its outputs;
    // all other guest registers remain in the generated context untouched.
    context.gpr[2] = shadow_.read_gpr(2U);
    context.gpr[3] = shadow_.read_gpr(3U);
    context.pc = shadow_.pc;
    context.gpr[0] = 0U;
  }

  [[nodiscard]] bool invoke_chained_call(AllegrexContext& context,
                                          GuestMemory::AotFastView* = nullptr) {
    const auto found = functions_.find(context.pc);
    if (found == functions_.end() || found->second == nullptr) {
      unsupported(context.pc, 0U, "generated target is not registered");
      return false;
    }
    found->second(*this, context);
    return !stopped_;
  }

  template <auto Function, std::uint32_t, std::uint16_t DirectEntryId = 0U,
            std::uint32_t = 0U>
  [[nodiscard]] bool invoke_chained_direct(
      AllegrexContext& context, GuestMemory::AotFastView* shared_memory = nullptr) {
    if constexpr (DirectEntryId != 0U &&
                  std::is_invocable_v<decltype(Function), Runtime&,
                                      AllegrexContext&, std::uint16_t,
                                      GuestMemory::AotFastView&>) {
      if (shared_memory != nullptr) {
        Function(*this, context, DirectEntryId, *shared_memory);
      } else {
        auto local_memory = memory().aot_fast_view();
        Function(*this, context, DirectEntryId, local_memory);
      }
    } else {
      Function(*this, context);
    }
    return !stopped_;
  }

  [[nodiscard]] std::uint32_t total_free_bytes() const noexcept {
    return services_.total_free_bytes();
  }

  [[nodiscard]] bool initialize_guest_bytes(
      const std::uint32_t address, const std::uint8_t* data,
      const std::uint32_t size, cpu::MemoryFault& fault) noexcept {
    return memory_.initialize(address, data, size, fault);
  }

 private:
  static std::string hex(const std::uint32_t value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string output("0x00000000");
    for (std::size_t index = 0U; index < 8U; ++index) {
      output[2U + index] = digits[(value >> ((7U - index) * 4U)) & 0x0fU];
    }
    return output;
  }

  void copy_to_shadow(const AllegrexContext& context) noexcept {
    shadow_.gpr = context.gpr;
    shadow_.hi = context.hi;
    shadow_.lo = context.lo;
    shadow_.pc = context.pc;
    shadow_.next_pc = context.pc + 4U;
    shadow_.in_delay_slot = false;
    shadow_.pending_exception = false;
    shadow_.fault = {};
    shadow_.runnable = true;
  }

  native_aot::NativeAotMemory memory_;
  cpu::CpuState shadow_;
  GuestMemory guest_memory_;
  runtime::NativeServices services_;
  struct GeneratedUnit final {
    std::uint32_t start{};
    std::uint32_t size{};
    RecompiledFunction function{};
    RecompiledEntryFunction entry{};
  };
  std::unordered_map<std::uint32_t, GeneratedUnit> generated_units_;
  std::unordered_map<std::uint32_t, RecompiledFunction> functions_;
  bool stopped_{};
  std::string stop_reason_;
};

}  // namespace psprecomp
