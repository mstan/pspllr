#include "runtime_host.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

namespace pruntime = psprecomp::runtime;

void require(const bool condition, const std::string& detail) {
  if (!condition) throw std::runtime_error(detail);
}

}  // namespace

int main() {
  try {
    {
      pruntime::InterpreterRuntime runtime;
      const auto report = runtime.run(1U);
      const auto loaded = runtime.load_generated(pruntime::generated_smoke_input());
      require(report.status == pruntime::RunStatus::NoInput &&
                  report.retired_instructions == 0U && loaded.ready(),
              "runtime executed without a sealed input");
    }

    {
      for (const auto mutation : {0U, 1U, 2U, 3U}) {
        pruntime::InterpreterRuntime runtime;
        auto altered = pruntime::generated_smoke_input();
        if (mutation == 0U) altered.words[0] ^= 1U;
        if (mutation == 1U) altered.id += "-mutated";
        if (mutation == 2U) altered.entry_pc += 4U;
        if (mutation == 3U) altered.return_sentinel -= 4U;
        const auto rejected = runtime.load_generated(altered);
        require(rejected.status == pruntime::LoadStatus::Rejected &&
                    runtime.main_state().pc == 0U &&
                    runtime.media_engine_state().runnable == false,
                "mutated generated input was installed");
      }
    }

    pruntime::InterpreterRuntime runtime;
    const auto input = pruntime::generated_smoke_input();
    const auto loaded = runtime.load_generated(input);
    require(loaded.ready() && runtime.main_state().pc == input.entry_pc &&
                runtime.main_state().read_gpr(31U) == input.return_sentinel &&
                runtime.media_engine_state().runnable == false,
            "runtime did not own the expected locked machine state");
    require(runtime.load_generated(input).status == pruntime::LoadStatus::AlreadyLoaded,
            "runtime accepted a second sealed input");

    const auto zero = runtime.run(0U);
    require(zero.status == pruntime::RunStatus::WatchdogExpired &&
                zero.retired_instructions == 0U && zero.cycle == 0U,
            "zero watchdog changed runtime state");
    const auto zero_again = runtime.run(0U);
    require(zero_again.memory_digest == zero.memory_digest &&
                zero_again.memory_digest.size() == 64U &&
                zero_again.pc == zero.pc && zero_again.cycle == zero.cycle,
            "runtime reporting changed machine state");
    const auto partial = runtime.run(2U);
    require(partial.status == pruntime::RunStatus::WatchdogExpired &&
                partial.retired_instructions == 2U && partial.cycle == 2U &&
                runtime.main_state().in_delay_slot,
            "runtime watchdog did not stop at the exact delay frontier");
    const auto rejected_watchdog = runtime.run(
        std::numeric_limits<std::size_t>::max());
    require(rejected_watchdog.status == pruntime::RunStatus::WatchdogRejected &&
                rejected_watchdog.retired_instructions == 2U,
            "overflowing watchdog was accepted");
    const auto completed = runtime.run(1U);
    require(completed.status == pruntime::RunStatus::Completed &&
                completed.retired_instructions == 3U && completed.cycle == 3U &&
                completed.v0 == 42U && completed.pc == input.return_sentinel &&
                !runtime.main_state().runnable &&
                !completed.profile_digest.empty(),
            "runtime did not complete its sealed interpreter input");
    require(runtime.run(1U).status == pruntime::RunStatus::AlreadyShutdown,
            "runtime re-entered after deterministic shutdown");

    std::cout << "runtime topology passed; profile="
              << completed.profile_digest << '\n';
    return EXIT_SUCCESS;
  } catch (const std::exception& error) {
    std::cerr << "runtime topology failed: " << error.what() << '\n';
    return EXIT_FAILURE;
  }
}
