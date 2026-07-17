#include "crucible/emitted_block_workloads.h"

#if defined(_MSC_VER)
#define PSP_BLOCK_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define PSP_BLOCK_NOINLINE __attribute__((noinline))
#else
#define PSP_BLOCK_NOINLINE
#endif

#define PSP_BLOCK_CHECKSUM_INIT UINT64_C(1469598103934665603)

static uint64_t block_mix(uint64_t checksum, uint32_t value) {
  checksum ^= value;
  return checksum * UINT64_C(1099511628211);
}

static psp_emitted_block_workload_report block_report(void) {
  psp_emitted_block_workload_report report = {
      PSP_BLOCK_CHECKSUM_INIT, 0, 0, 0, 0, 0, 0, 0, PSP_EMITTED_FAST};
  return report;
}

static int account_access(psp_emitted_block_workload_report* report,
                          psp_emitted_result result, uint32_t value) {
  ++report->accesses;
  report->terminal_result = result;
  switch (result) {
    case PSP_EMITTED_FAST:
      ++report->fast;
      break;
    case PSP_EMITTED_REPLAYED:
      ++report->replayed;
      break;
    case PSP_EMITTED_DEOPT:
      ++report->deopts;
      return 0;
    case PSP_EMITTED_ERROR:
      ++report->errors;
      return 0;
  }
  report->checksum = block_mix(report->checksum, value);
  return 1;
}

#define SITE_STORE(index, offset, value_expression)                         \
  do {                                                                      \
    const uint32_t block_value = (value_expression);                        \
    psp_emitted_span site_span = {0};                                       \
    psp_emitted_result block_result = psp_emitted_classify_span(            \
        context, base_address + UINT32_C(offset), sizeof(uint32_t),         \
        sites[index].line_size, PSP_EMITTED_PRIVILEGE_USER, &site_span);    \
    if (block_result == PSP_EMITTED_FAST)                                   \
      block_result = psp_emitted_site_store_u32(                            \
          context, &sites[index], &site_span, 0, block_value);              \
    if (!account_access(&report, block_result, block_value)) return report; \
  } while (0)

#define SITE_LOAD(index, offset)                                            \
  do {                                                                      \
    uint32_t block_value = 0;                                               \
    psp_emitted_span site_span = {0};                                       \
    psp_emitted_result block_result = psp_emitted_classify_span(            \
        context, base_address + UINT32_C(offset), sizeof(uint32_t),         \
        sites[index].line_size, PSP_EMITTED_PRIVILEGE_USER, &site_span);    \
    if (block_result == PSP_EMITTED_FAST)                                   \
      block_result = psp_emitted_site_load_u32(                             \
          context, &sites[index], &site_span, 0, &block_value);             \
    if (!account_access(&report, block_result, block_value)) return report; \
  } while (0)

#define LEASE_BEGIN(byte_span)                                              \
  do {                                                                      \
    psp_emitted_result block_result = psp_emitted_classify_span(            \
        context, base_address, UINT32_C(byte_span),                         \
        authorization_site->line_size,                                     \
        PSP_EMITTED_PRIVILEGE_USER, &classification);                       \
    report.terminal_result = block_result;                                  \
    if (block_result != PSP_EMITTED_FAST) {                                 \
      if (block_result == PSP_EMITTED_DEOPT)                                \
        ++report.deopts;                                                    \
      else                                                                  \
        ++report.errors;                                                    \
      return report;                                                        \
    }                                                                       \
    block_result = psp_emitted_block_begin(                                 \
        context, 0, &classification, &block);                               \
    report.terminal_result = block_result;                                  \
    if (block_result != PSP_EMITTED_FAST) {                                 \
      ++report.errors;                                                      \
      return report;                                                        \
    }                                                                       \
    ++report.block_entries;                                                 \
    block_result = psp_emitted_block_authorize(                             \
        &block, authorization_site, &classification,                       \
        PSP_EMITTED_ACCESS_DATA, &lease);                                   \
    report.terminal_result = block_result;                                  \
    if (block_result != PSP_EMITTED_FAST) {                                 \
      if (block_result == PSP_EMITTED_DEOPT)                                \
        ++report.deopts;                                                    \
      else                                                                  \
        ++report.errors;                                                    \
      return report;                                                        \
    }                                                                       \
    ++report.authorizations;                                                \
  } while (0)

/* Keep all fast-path accounting lexical: no out-of-line call is permitted
 * between the once-per-block authorization and a dominated lease use. */
#define LEASE_ACCOUNT(block_result, block_value)                            \
  do {                                                                      \
    ++report.accesses;                                                      \
    report.terminal_result = (block_result);                                \
    if ((block_result) != PSP_EMITTED_FAST) {                               \
      const psp_emitted_result exited_result =                              \
          psp_emitted_block_exit(&block, (block_result));                   \
      report.terminal_result = exited_result;                               \
      if (exited_result == PSP_EMITTED_DEOPT)                               \
        ++report.deopts;                                                    \
      else                                                                  \
        ++report.errors;                                                    \
      return report;                                                        \
    }                                                                       \
    ++report.fast;                                                          \
    report.checksum =                                                       \
        (report.checksum ^ (block_value)) * UINT64_C(1099511628211);        \
  } while (0)

#define LEASE_STORE(offset, value_expression)                               \
  do {                                                                      \
    const uint32_t block_value = (value_expression);                        \
    const psp_emitted_result block_result = psp_emitted_lease_store_u32(    \
        &lease, UINT32_C(offset), block_value);                             \
    LEASE_ACCOUNT(block_result, block_value);                               \
  } while (0)

#define LEASE_LOAD(offset)                                                  \
  do {                                                                      \
    uint32_t block_value = 0;                                               \
    const psp_emitted_result block_result = psp_emitted_lease_load_u32(     \
        &lease, UINT32_C(offset), &block_value);                            \
    LEASE_ACCOUNT(block_result, block_value);                               \
  } while (0)

#define SITE_PAIR(first_index, offset, salt)                               \
  SITE_STORE(first_index, offset, seed ^ UINT32_C(salt));                  \
  SITE_LOAD(first_index + 1, offset)

#define LEASE_PAIR(offset, salt)                                            \
  LEASE_STORE(offset, seed ^ UINT32_C(salt));                              \
  LEASE_LOAD(offset)

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_site_block_1(psp_emitted_context* context,
                             psp_emitted_site sites[1],
                             uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  SITE_STORE(0, 0, seed ^ UINT32_C(0x9e3779b9));
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_site_block_4(psp_emitted_context* context,
                             psp_emitted_site sites[4],
                             uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  SITE_PAIR(0, 0, 0x9e3779b9);
  SITE_PAIR(2, 8, 0x3c6ef372);
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_site_block_16(psp_emitted_context* context,
                              psp_emitted_site sites[16],
                              uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  SITE_PAIR(0, 0, 0x9e3779b9);
  SITE_PAIR(2, 8, 0x3c6ef372);
  SITE_PAIR(4, 16, 0xdaa66d2b);
  SITE_PAIR(6, 24, 0x78dde6e4);
  SITE_PAIR(8, 32, 0x1715609d);
  SITE_PAIR(10, 40, 0xb54cda56);
  SITE_PAIR(12, 48, 0x5384540f);
  SITE_PAIR(14, 56, 0xf1bbcdc8);
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_lease_block_1(psp_emitted_context* context,
                              const psp_emitted_site* authorization_site,
                              uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  psp_emitted_block block = {0};
  psp_emitted_lease lease = {0};
  psp_emitted_span classification = {0};
  LEASE_BEGIN(4);
  LEASE_STORE(0, seed ^ UINT32_C(0x9e3779b9));
  psp_emitted_block_release(&block);
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_lease_block_4(psp_emitted_context* context,
                              const psp_emitted_site* authorization_site,
                              uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  psp_emitted_block block = {0};
  psp_emitted_lease lease = {0};
  psp_emitted_span classification = {0};
  LEASE_BEGIN(12);
  LEASE_PAIR(0, 0x9e3779b9);
  LEASE_PAIR(8, 0x3c6ef372);
  psp_emitted_block_release(&block);
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_lease_block_16(psp_emitted_context* context,
                               const psp_emitted_site* authorization_site,
                               uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  psp_emitted_block block = {0};
  psp_emitted_lease lease = {0};
  psp_emitted_span classification = {0};
  LEASE_BEGIN(60);
  LEASE_PAIR(0, 0x9e3779b9);
  LEASE_PAIR(8, 0x3c6ef372);
  LEASE_PAIR(16, 0xdaa66d2b);
  LEASE_PAIR(24, 0x78dde6e4);
  LEASE_PAIR(32, 0x1715609d);
  LEASE_PAIR(40, 0xb54cda56);
  LEASE_PAIR(48, 0x5384540f);
  LEASE_PAIR(56, 0xf1bbcdc8);
  psp_emitted_block_release(&block);
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_lease_guest_call_split_2(
    psp_emitted_context* context,
    const psp_emitted_site* authorization_site,
    uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  psp_emitted_block block = {0};
  psp_emitted_lease lease = {0};
  psp_emitted_span classification = {0};
  psp_emitted_result barrier_result;
  LEASE_BEGIN(4);
  LEASE_STORE(0, seed ^ UINT32_C(0x9e3779b9));
  barrier_result = psp_emitted_block_barrier(
      &block, PSP_EMITTED_BARRIER_GUEST_CALL);
  report.terminal_result = barrier_result;
  if (barrier_result != PSP_EMITTED_FAST) {
    ++report.errors;
    return report;
  }
  LEASE_BEGIN(4);
  LEASE_LOAD(0);
  psp_emitted_block_release(&block);
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_lease_distinct_guest_loads(
    psp_emitted_context* context,
    const psp_emitted_site* authorization_site,
    uint32_t first_guest_address, uint32_t second_guest_address) {
  psp_emitted_block_workload_report report = block_report();
  const uint32_t addresses[2] = {first_guest_address, second_guest_address};
  uint32_t index;
  for (index = 0; index < 2; ++index) {
    psp_emitted_span classification = {0};
    psp_emitted_block block = {0};
    psp_emitted_lease lease = {0};
    uint32_t value = 0;
    psp_emitted_result result = psp_emitted_classify_span(
        context, addresses[index], sizeof(uint32_t),
        authorization_site->line_size, PSP_EMITTED_PRIVILEGE_KERNEL,
        &classification);
    report.terminal_result = result;
    if (result != PSP_EMITTED_FAST) {
      if (result == PSP_EMITTED_DEOPT)
        ++report.deopts;
      else
        ++report.errors;
      return report;
    }
    result = psp_emitted_block_begin(context, 0, &classification, &block);
    if (result == PSP_EMITTED_FAST) {
      ++report.block_entries;
      result = psp_emitted_block_authorize(
          &block, authorization_site, &classification,
          PSP_EMITTED_ACCESS_DATA, &lease);
    }
    if (result == PSP_EMITTED_FAST) {
      ++report.authorizations;
      result = psp_emitted_lease_load_u32(&lease, 0, &value);
    }
    if (!account_access(&report, result, value)) {
      (void)psp_emitted_block_exit(&block, result);
      return report;
    }
    psp_emitted_block_release(&block);
  }
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_hybrid_block_1(psp_emitted_context* context,
                               psp_emitted_site sites[1],
                               uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  SITE_STORE(0, 0, seed ^ UINT32_C(0x9e3779b9));
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_hybrid_block_4(psp_emitted_context* context,
                               const psp_emitted_site* authorization_site,
                               uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  psp_emitted_block block = {0};
  psp_emitted_lease lease = {0};
  psp_emitted_span classification = {0};
  LEASE_BEGIN(12);
  LEASE_PAIR(0, 0x9e3779b9);
  LEASE_PAIR(8, 0x3c6ef372);
  psp_emitted_block_release(&block);
  return report;
}

PSP_BLOCK_NOINLINE psp_emitted_block_workload_report
psp_emitted_run_hybrid_block_16(psp_emitted_context* context,
                                const psp_emitted_site* authorization_site,
                                uint32_t base_address, uint32_t seed) {
  psp_emitted_block_workload_report report = block_report();
  psp_emitted_block block = {0};
  psp_emitted_lease lease = {0};
  psp_emitted_span classification = {0};
  LEASE_BEGIN(60);
  LEASE_PAIR(0, 0x9e3779b9);
  LEASE_PAIR(8, 0x3c6ef372);
  LEASE_PAIR(16, 0xdaa66d2b);
  LEASE_PAIR(24, 0x78dde6e4);
  LEASE_PAIR(32, 0x1715609d);
  LEASE_PAIR(40, 0xb54cda56);
  LEASE_PAIR(48, 0x5384540f);
  LEASE_PAIR(56, 0xf1bbcdc8);
  psp_emitted_block_release(&block);
  return report;
}

#undef LEASE_PAIR
#undef SITE_PAIR
#undef LEASE_LOAD
#undef LEASE_STORE
#undef LEASE_ACCOUNT
#undef LEASE_BEGIN
#undef SITE_LOAD
#undef SITE_STORE
#undef PSP_BLOCK_CHECKSUM_INIT
#undef PSP_BLOCK_NOINLINE
