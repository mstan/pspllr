#ifndef PSP_CRUCIBLE_EMITTED_BLOCK_WORKLOADS_H
#define PSP_CRUCIBLE_EMITTED_BLOCK_WORKLOADS_H

#include <stdint.h>

#include "crucible/emitted.h"

#if PSP_EMITTED_ABI_VERSION != UINT32_C(3)
#error "the provisional block workload is pinned to emitted ABI v3"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Narrow, provisional experiment for the ABI-v3 block lease.  Each exported
 * function is a separately compiled, fixed-shape C symbol: the suffix is the
 * exact number of statically emitted guest memory accesses in the function.
 * There is deliberately no run-time access-count or workload dispatch.
 */
typedef struct psp_emitted_block_workload_report {
  uint64_t checksum;
  uint64_t accesses;
  uint64_t fast;
  uint64_t replayed;
  uint64_t deopts;
  uint64_t errors;
  uint64_t block_entries;
  uint64_t authorizations;
  psp_emitted_result terminal_result;
} psp_emitted_block_workload_report;

psp_emitted_block_workload_report psp_emitted_run_site_block_1(
    psp_emitted_context* context, psp_emitted_site sites[1],
    uint32_t base_address, uint32_t seed);
psp_emitted_block_workload_report psp_emitted_run_site_block_4(
    psp_emitted_context* context, psp_emitted_site sites[4],
    uint32_t base_address, uint32_t seed);
psp_emitted_block_workload_report psp_emitted_run_site_block_16(
    psp_emitted_context* context, psp_emitted_site sites[16],
    uint32_t base_address, uint32_t seed);

psp_emitted_block_workload_report psp_emitted_run_lease_block_1(
    psp_emitted_context* context, const psp_emitted_site* authorization_site,
    uint32_t base_address, uint32_t seed);
psp_emitted_block_workload_report psp_emitted_run_lease_block_4(
    psp_emitted_context* context, const psp_emitted_site* authorization_site,
    uint32_t base_address, uint32_t seed);
psp_emitted_block_workload_report psp_emitted_run_lease_block_16(
    psp_emitted_context* context, const psp_emitted_site* authorization_site,
    uint32_t base_address, uint32_t seed);

/* Two fixed lease segments separated by an exact guest-call barrier. The
 * second dominated access is reachable only after a fresh begin+authorize. */
psp_emitted_block_workload_report
psp_emitted_run_lease_guest_call_split_2(
    psp_emitted_context* context,
    const psp_emitted_site* authorization_site,
    uint32_t base_address, uint32_t seed);

/*
 * Provisional compile-time hybrid selected from the GCC crossover probe:
 * a single static access retains its per-access site, while four and sixteen
 * same-line, barrier-free accesses use one cooperative lease.  These remain
 * separate fixed C symbols so the measured path contains no run-time selector.
 */
psp_emitted_block_workload_report psp_emitted_run_hybrid_block_1(
    psp_emitted_context* context, psp_emitted_site sites[1],
    uint32_t base_address, uint32_t seed);
psp_emitted_block_workload_report psp_emitted_run_hybrid_block_4(
    psp_emitted_context* context, const psp_emitted_site* authorization_site,
    uint32_t base_address, uint32_t seed);
psp_emitted_block_workload_report psp_emitted_run_hybrid_block_16(
    psp_emitted_context* context, const psp_emitted_site* authorization_site,
    uint32_t base_address, uint32_t seed);

#ifdef __cplusplus
}
#endif

#endif
