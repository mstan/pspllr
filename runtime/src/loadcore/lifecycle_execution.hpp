#pragma once

#include "machine_memory.hpp"

namespace psprecomp::loadcore {

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
// Explicit-fixture-only fault injection. This is a free-function seam; it
// does not alter the production session object layout or the fixture image.
enum class LifecycleExecutionTestProbe : std::uint8_t {
  EligibleInterrupt,
  IllegalFetchedInstruction,
};
void set_lifecycle_execution_test_probe(LifecycleExecutionTestProbe probe);
#endif

}  // namespace psprecomp::loadcore
