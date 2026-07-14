#ifndef PSP_CRUCIBLE_EMITTED_WORKLOADS_H
#define PSP_CRUCIBLE_EMITTED_WORKLOADS_H

#include <stdint.h>

#include "crucible/emitted.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum psp_emitted_workload_kind {
  PSP_EMITTED_WORKLOAD_MEMCPY = 0,
  PSP_EMITTED_WORKLOAD_MEMSET = 1,
  PSP_EMITTED_WORKLOAD_CONTEXT = 2,
  PSP_EMITTED_WORKLOAD_RELOCATION = 3
} psp_emitted_workload_kind;

typedef struct psp_emitted_workload_report {
  uint64_t checksum;
  uint64_t accesses;
  uint64_t fast;
  uint64_t replayed;
  uint64_t deopts;
  uint64_t errors;
} psp_emitted_workload_report;

/*
 * The inline and helper entry points execute identical C workloads. The
 * inline form calls emitted.h's typed static-inline accessors at each emitted
 * access site. The helper form routes each access through a noinline C
 * function, modeling a conventional out-of-line load/store helper ABI.
 * Sites are caller-owned and retain the last resolved line across loop
 * iterations. The complete guard still executes at every access; this is a
 * per-site cache, not the once-per-block guard hoisting required by PLAN.md.
 */
psp_emitted_workload_report psp_emitted_run_inline_workload(
    psp_emitted_context* context, psp_emitted_site* first,
    psp_emitted_site* second, psp_emitted_workload_kind kind,
    uint32_t first_address, uint32_t second_address, uint32_t words,
    uint32_t seed);

psp_emitted_workload_report psp_emitted_run_helper_workload(
    psp_emitted_context* context, psp_emitted_site* first,
    psp_emitted_site* second, psp_emitted_workload_kind kind,
    uint32_t first_address, uint32_t second_address, uint32_t words,
    uint32_t seed);

/* Direct host-memory lower bound with the same data dependencies. */
psp_emitted_workload_report psp_emitted_run_direct_workload(
    uint32_t* first, uint32_t* second, psp_emitted_workload_kind kind,
    uint32_t words, uint32_t seed);

const char* psp_emitted_workload_name(psp_emitted_workload_kind kind);

#ifdef __cplusplus
}
#endif

#endif
