#define PSP_EMITTED_CANONICAL_BACKEND_API 1
#include "crucible/emitted_workloads.h"

#define psp_emitted_load_u32 psp_emitted_canonical_load_u32
#define psp_emitted_store_u32 psp_emitted_canonical_store_u32

#include <stddef.h>

#if defined(_MSC_VER)
#define PSP_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define PSP_NOINLINE __attribute__((noinline))
#else
#define PSP_NOINLINE
#endif

typedef psp_emitted_result (*load_fn)(psp_emitted_context*, psp_emitted_site*,
                                      uint32_t, uint32_t*);
typedef psp_emitted_result (*store_fn)(psp_emitted_context*, psp_emitted_site*,
                                       uint32_t, uint32_t);

static PSP_NOINLINE psp_emitted_result helper_load_u32(
    psp_emitted_context* context, psp_emitted_site* site, uint32_t address,
    uint32_t* value) {
  return psp_emitted_load_u32(context, site, address, value);
}

static PSP_NOINLINE psp_emitted_result helper_store_u32(
    psp_emitted_context* context, psp_emitted_site* site, uint32_t address,
    uint32_t value) {
  return psp_emitted_store_u32(context, site, address, value);
}

static void account(psp_emitted_workload_report* report,
                    psp_emitted_result result) {
  ++report->accesses;
  switch (result) {
    case PSP_EMITTED_FAST:
      ++report->fast;
      break;
    case PSP_EMITTED_REPLAYED:
      ++report->replayed;
      break;
    case PSP_EMITTED_DEOPT:
      ++report->deopts;
      break;
    case PSP_EMITTED_ERROR:
      ++report->errors;
      break;
  }
}

static uint64_t mix(uint64_t checksum, uint32_t value) {
  checksum ^= value;
  return checksum * UINT64_C(1099511628211);
}

static psp_emitted_workload_report run_accessors(
    psp_emitted_context* context, psp_emitted_site* first,
    psp_emitted_site* second, psp_emitted_workload_kind kind,
    uint32_t first_address, uint32_t second_address, uint32_t words,
    uint32_t seed, load_fn load, store_fn store) {
  psp_emitted_workload_report report = {UINT64_C(1469598103934665603), 0, 0,
                                        0, 0, 0};
  uint32_t index;
  for (index = 0; index < words; ++index) {
    const uint32_t offset = index * UINT32_C(4);
    uint32_t value = 0;
    psp_emitted_result result;
    switch (kind) {
      case PSP_EMITTED_WORKLOAD_MEMCPY:
        result = load(context, first, first_address + offset, &value);
        account(&report, result);
        if (result == PSP_EMITTED_DEOPT || result == PSP_EMITTED_ERROR) break;
        result = store(context, second, second_address + offset, value);
        account(&report, result);
        report.checksum = mix(report.checksum, value);
        break;
      case PSP_EMITTED_WORKLOAD_MEMSET:
        value = seed;
        result = store(context, first, first_address + offset, value);
        account(&report, result);
        report.checksum = mix(report.checksum, value);
        break;
      case PSP_EMITTED_WORKLOAD_CONTEXT:
        value = seed ^ (UINT32_C(0x9e3779b9) * (index + UINT32_C(1)));
        result = store(context, first, first_address + offset, value);
        account(&report, result);
        if (result == PSP_EMITTED_DEOPT || result == PSP_EMITTED_ERROR) break;
        result = load(context, first, first_address + offset, &value);
        account(&report, result);
        report.checksum = mix(report.checksum, value);
        break;
      case PSP_EMITTED_WORKLOAD_RELOCATION:
        result = load(context, first, first_address + offset, &value);
        account(&report, result);
        if (result == PSP_EMITTED_DEOPT || result == PSP_EMITTED_ERROR) break;
        value += seed;
        result = store(context, first, first_address + offset, value);
        account(&report, result);
        report.checksum = mix(report.checksum, value);
        break;
    }
  }
  return report;
}

/* Kept separate from run_accessors so the compiler sees direct calls to the
 * static-inline typed accessors instead of an indirect function pointer. */
static psp_emitted_workload_report run_inline_accessors(
    psp_emitted_context* context, psp_emitted_site* first,
    psp_emitted_site* second, psp_emitted_workload_kind kind,
    uint32_t first_address, uint32_t second_address, uint32_t words,
    uint32_t seed) {
  psp_emitted_workload_report report = {UINT64_C(1469598103934665603), 0, 0,
                                        0, 0, 0};
  uint32_t index;
  for (index = 0; index < words; ++index) {
    const uint32_t offset = index * UINT32_C(4);
    uint32_t value = 0;
    psp_emitted_result result;
    switch (kind) {
      case PSP_EMITTED_WORKLOAD_MEMCPY:
        result = psp_emitted_load_u32(context, first,
                                      first_address + offset, &value);
        account(&report, result);
        if (result == PSP_EMITTED_DEOPT || result == PSP_EMITTED_ERROR) break;
        result = psp_emitted_store_u32(context, second,
                                       second_address + offset, value);
        account(&report, result);
        report.checksum = mix(report.checksum, value);
        break;
      case PSP_EMITTED_WORKLOAD_MEMSET:
        value = seed;
        result = psp_emitted_store_u32(context, first,
                                       first_address + offset, value);
        account(&report, result);
        report.checksum = mix(report.checksum, value);
        break;
      case PSP_EMITTED_WORKLOAD_CONTEXT:
        value = seed ^ (UINT32_C(0x9e3779b9) * (index + UINT32_C(1)));
        result = psp_emitted_store_u32(context, first,
                                       first_address + offset, value);
        account(&report, result);
        if (result == PSP_EMITTED_DEOPT || result == PSP_EMITTED_ERROR) break;
        result = psp_emitted_load_u32(context, first,
                                      first_address + offset, &value);
        account(&report, result);
        report.checksum = mix(report.checksum, value);
        break;
      case PSP_EMITTED_WORKLOAD_RELOCATION:
        result = psp_emitted_load_u32(context, first,
                                      first_address + offset, &value);
        account(&report, result);
        if (result == PSP_EMITTED_DEOPT || result == PSP_EMITTED_ERROR) break;
        value += seed;
        result = psp_emitted_store_u32(context, first,
                                       first_address + offset, value);
        account(&report, result);
        report.checksum = mix(report.checksum, value);
        break;
    }
  }
  return report;
}

psp_emitted_workload_report psp_emitted_run_inline_workload(
    psp_emitted_context* context, psp_emitted_site* first,
    psp_emitted_site* second, psp_emitted_workload_kind kind,
    uint32_t first_address, uint32_t second_address, uint32_t words,
    uint32_t seed) {
  return run_inline_accessors(context, first, second, kind, first_address,
                              second_address, words, seed);
}

psp_emitted_workload_report psp_emitted_run_helper_workload(
    psp_emitted_context* context, psp_emitted_site* first,
    psp_emitted_site* second, psp_emitted_workload_kind kind,
    uint32_t first_address, uint32_t second_address, uint32_t words,
    uint32_t seed) {
  return run_accessors(context, first, second, kind, first_address,
                       second_address, words, seed, helper_load_u32,
                       helper_store_u32);
}

psp_emitted_workload_report psp_emitted_run_direct_workload(
    uint32_t* first, uint32_t* second, psp_emitted_workload_kind kind,
    uint32_t words, uint32_t seed) {
  psp_emitted_workload_report report = {UINT64_C(1469598103934665603), 0, 0,
                                        0, 0, 0};
  uint32_t index;
  for (index = 0; index < words; ++index) {
    uint32_t value = 0;
    switch (kind) {
      case PSP_EMITTED_WORKLOAD_MEMCPY:
        value = first[index];
        second[index] = value;
        report.accesses += 2;
        break;
      case PSP_EMITTED_WORKLOAD_MEMSET:
        value = seed;
        first[index] = value;
        ++report.accesses;
        break;
      case PSP_EMITTED_WORKLOAD_CONTEXT:
        value = seed ^ (UINT32_C(0x9e3779b9) * (index + UINT32_C(1)));
        first[index] = value;
        value = first[index];
        report.accesses += 2;
        break;
      case PSP_EMITTED_WORKLOAD_RELOCATION:
        value = first[index] + seed;
        first[index] = value;
        report.accesses += 2;
        break;
    }
    report.checksum = mix(report.checksum, value);
  }
  return report;
}

const char* psp_emitted_workload_name(psp_emitted_workload_kind kind) {
  switch (kind) {
    case PSP_EMITTED_WORKLOAD_MEMCPY:
      return "load-fed-memcpy-4KiB";
    case PSP_EMITTED_WORKLOAD_MEMSET:
      return "memset-4KiB";
    case PSP_EMITTED_WORKLOAD_CONTEXT:
      return "context-save-restore";
    case PSP_EMITTED_WORKLOAD_RELOCATION:
      return "relocation-loop";
  }
  return "unknown";
}

#undef PSP_NOINLINE
