#pragma once

#include "prx_loader.hpp"
#include "scheduler.hpp"

#include <cstddef>
#include <cstdint>

namespace psprecomp::baremetal {

// Stops a CPU before it executes an inventoried PRX function stub. Import
// dispatch is deliberately outside the loader: an unresolved stub is an
// execution boundary, never permission to run the guest's inert placeholder.
class PrxImportBoundary final : public cpu::InstructionBoundary {
 public:
  explicit PrxImportBoundary(const LoadedPrx& loaded) noexcept
      : loaded_(loaded) {}

  bool stop_before(const cpu::CoreId core,
                   const cpu::CpuState& state) noexcept override {
    if (core != cpu::CoreId::Main) return false;
    for (const auto& library : loaded_.imports) {
      for (std::size_t index = 0; index < library.function_nids.size();
           ++index) {
        const auto stub = static_cast<std::uint64_t>(library.function_stubs) +
                          static_cast<std::uint64_t>(index) * 8U;
        if (stub == state.pc) {
          library_ = &library;
          function_index_ = index;
          return true;
        }
      }
    }
    return false;
  }

  [[nodiscard]] const ImportLibrary* library() const noexcept {
    return library_;
  }

  [[nodiscard]] std::size_t function_index() const noexcept {
    return function_index_;
  }

  [[nodiscard]] std::uint32_t function_nid() const noexcept {
    return library_ == nullptr ? 0U : library_->function_nids[function_index_];
  }

 private:
  const LoadedPrx& loaded_;
  const ImportLibrary* library_{};
  std::size_t function_index_{};
};

}  // namespace psprecomp::baremetal
