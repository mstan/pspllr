#pragma once

#include "compiled_runtime.h"

#include "interpreter.hpp"
#include "scheduler.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace psprecomp::dispatch {
class SingleMainCompiledDispatcher;
}

struct PspCompiledRuntime final {
 public:
  struct Impl;

  PspCompiledRuntime(psprecomp::cpu::CpuState& state,
                     psprecomp::cpu::Memory& memory,
                     psprecomp::cpu::InstructionTiming timing,
                     std::size_t instruction_budget);
  ~PspCompiledRuntime();

  PspCompiledRuntime(const PspCompiledRuntime&) = delete;
  PspCompiledRuntime& operator=(const PspCompiledRuntime&) = delete;
  PspCompiledRuntime(PspCompiledRuntime&&) noexcept;
  PspCompiledRuntime& operator=(PspCompiledRuntime&&) noexcept;
  [[nodiscard]] bool valid() const noexcept;
  // True only after an invocation has completely relinquished its staged
  // instruction and authoritative memory-dispatch state. Dispatchers must
  // require this before handing the CpuState back to the scheduler or
  // interpreter.
  [[nodiscard]] bool quiescent_for_handoff() const noexcept;
 private:
  std::unique_ptr<Impl> impl_;

  // Consumes the one authoritative fetched word retained by an eligible
  // CONTENT_MISMATCH exit and executes the interpreter's shared post-fetch
  // body without fetching again. Only the hardened outer dispatcher may
  // request this handoff; generated program adapters cannot.
  [[nodiscard]] bool consume_captured_content_mismatch(
      const PspCompiledExitV1& mismatch,
      const psprecomp::cpu::Interpreter& interpreter,
      psprecomp::cpu::StepResult& output);
  friend class psprecomp::dispatch::SingleMainCompiledDispatcher;

  friend int psprecomp_compiled_enter(PspCompiledRuntime*,
                                      const PspCompiledBlockV1*,
                                      PspCompiledExitV1*) noexcept;
  friend int psprecomp_compiled_begin_instruction(PspCompiledRuntime*,
                                                  std::uint32_t,
                                                  std::uint32_t,
                                                  PspCompiledExitV1*) noexcept;
  friend int psprecomp_compiled_read_gpr(PspCompiledRuntime*, std::uint32_t,
                                         std::uint32_t*, PspCompiledExitV1*) noexcept;
  friend int psprecomp_compiled_write_gpr(PspCompiledRuntime*, std::uint32_t,
                                          std::uint32_t, PspCompiledExitV1*) noexcept;
  friend int psprecomp_compiled_store(PspCompiledRuntime*, std::uint32_t,
                                      std::uint32_t, std::uint32_t,
                                      PspCompiledExitV1*) noexcept;
  friend int psprecomp_compiled_retire_linear(PspCompiledRuntime*,
                                              PspCompiledExitV1*) noexcept;
  friend int psprecomp_compiled_retire_delayed_transfer(PspCompiledRuntime*,
                                                        std::uint32_t,
                                                        PspCompiledExitV1*) noexcept;
  friend int psprecomp_compiled_leave(PspCompiledRuntime*,
                                      PspCompiledExitV1*) noexcept;
};
