#pragma once

#include "machine_memory.hpp"

namespace psprecomp::loadcore {

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
// Explicit-fixture-only probes.  This free-function seam does not widen the
// fixed framebuffer session API or alter any authority-bearing class layout.
enum class FramebufferExecutionTestProbe : std::uint8_t {
  EligibleInterrupt,
  BudgetMinusOne,
  BudgetPlusOne,
  IllegalFetchedInstruction,
};
void set_framebuffer_execution_test_probe(FramebufferExecutionTestProbe probe);
#endif

}  // namespace psprecomp::loadcore
