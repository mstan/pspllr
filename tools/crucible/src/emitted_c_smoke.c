#include "crucible/emitted.h"

#include <stdint.h>

static psp_emitted_result unexpected_load(psp_emitted_context* context,
                                          psp_emitted_site* site,
                                          uint32_t address, uint32_t size,
                                          uint32_t* value) {
  (void)context;
  (void)site;
  (void)address;
  (void)size;
  (void)value;
  return PSP_EMITTED_ERROR;
}

static psp_emitted_result unexpected_store(psp_emitted_context* context,
                                           psp_emitted_site* site,
                                           uint32_t address, uint32_t size,
                                           uint32_t value) {
  (void)context;
  (void)site;
  (void)address;
  (void)size;
  (void)value;
  return PSP_EMITTED_ERROR;
}

int main(void) {
  uint8_t line[64] = {0};
  uint8_t dirty = 0;
  uint64_t age = 0;
  uint64_t clock = 0;
  uint64_t generation = 7;
  uint64_t fast_hits = 0;
  uint64_t guard_misses = 0;
  uint64_t generation_rejects = 0;
  uint64_t active_block_token = 0;
  uint64_t next_block_token = 1;
  uint64_t block_entries = 0;
  uint64_t block_authorizations = 0;
  uint64_t block_fast_hits = 0;
  uint64_t block_deopts = 0;
  uint64_t block_revocations = 0;
  uint8_t active_block_core = UINT8_MAX;
  uint64_t barrier_reason_counts[PSP_EMITTED_BARRIER_REASON_COUNT] = {0};
  uint32_t value = 0;
  psp_emitted_context context = {
      .owner_cookie = 11,
      .slow_load = unexpected_load,
      .slow_store = unexpected_store,
      .fast_hits = &fast_hits,
      .guard_misses = &guard_misses,
      .generation_rejects = &generation_rejects,
      .active_block_token = &active_block_token,
      .next_block_token = &next_block_token,
      .block_entries = &block_entries,
      .block_authorizations = &block_authorizations,
      .block_fast_hits = &block_fast_hits,
      .block_deopts = &block_deopts,
      .block_revocations = &block_revocations,
      .active_block_core = &active_block_core,
      .abi_version = PSP_EMITTED_ABI_VERSION,
      .address_limit = 64,
      .barrier_owner = &context,
      .barrier_reason_counts = barrier_reason_counts,
      .barrier_reason_count = PSP_EMITTED_BARRIER_REASON_COUNT};
  psp_emitted_site site = {&context, 11,   line, &dirty, &age, &clock,
                           &generation, 7, 0,    64,     0,    0, {0, 0}};
  psp_emitted_block block = {0};
  psp_emitted_lease lease = {0};

  if (psp_emitted_store_u32(&context, &site, 4, UINT32_C(0x44332211)) !=
          PSP_EMITTED_FAST ||
      psp_emitted_load_u32(&context, &site, 4, &value) != PSP_EMITTED_FAST ||
      value != UINT32_C(0x44332211) || dirty != 1 || fast_hits != 2 ||
      guard_misses != 0 || generation_rejects != 0) {
    return 1;
  }
  if (psp_emitted_block_begin(&context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 4, 4, &lease) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_load_u32(&block, &lease, 4, &value) !=
          PSP_EMITTED_FAST ||
      psp_emitted_lease_load_u32(&lease, 0, &value) != PSP_EMITTED_FAST ||
      value != UINT32_C(0x44332211) || block_entries != 1 ||
      block_authorizations != 1 || block_fast_hits != 2) {
    return 2;
  }
  if (psp_emitted_block_barrier(&block, PSP_EMITTED_BARRIER_GUEST_CALL) !=
          PSP_EMITTED_FAST ||
      active_block_token != 0 || active_block_core != UINT8_MAX ||
      barrier_reason_counts[PSP_EMITTED_BARRIER_GUEST_CALL] != 1) {
    return 3;
  }
  if (psp_emitted_load_u32(&context, &site, 4, 0) != PSP_EMITTED_ERROR) {
    return 4;
  }
  context.abi_version = 0;
  if (psp_emitted_load_u32(&context, &site, 4, &value) != PSP_EMITTED_ERROR) {
    return 5;
  }
  context.abi_version = PSP_EMITTED_ABI_VERSION;
  site.cpu = 2;
  if (psp_emitted_load_u32(&context, &site, 4, &value) != PSP_EMITTED_ERROR) {
    return 6;
  }
  return 0;
}
