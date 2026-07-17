#include "crucible/emitted.h"

#include <stddef.h>
#include <stdint.h>

typedef struct emitted_context_v2_prefix {
  void* opaque;
  uint64_t owner_cookie;
  psp_emitted_slow_load_fn slow_load;
  psp_emitted_slow_store_fn slow_store;
  uint64_t* fast_hits;
  uint64_t* guard_misses;
  uint64_t* generation_rejects;
  uint64_t* active_block_token;
  uint64_t* next_block_token;
  uint64_t* block_entries;
  uint64_t* block_authorizations;
  uint64_t* block_fast_hits;
  uint64_t* block_deopts;
  uint64_t* block_revocations;
  uint32_t abi_version;
  uint32_t address_limit;
} emitted_context_v2_prefix;

typedef struct emitted_context_v3_prefix {
  emitted_context_v2_prefix v2;
  uint8_t* active_block_core;
  const psp_emitted_context* barrier_owner;
  uint64_t* barrier_reason_counts;
  uint32_t barrier_reason_count;
} emitted_context_v3_prefix;

typedef char emitted_v2_prefix_size_is_stable[
    sizeof(emitted_context_v2_prefix) ==
            offsetof(psp_emitted_context, active_block_core)
        ? 1
        : -1];
typedef char emitted_v3_prefix_size_is_stable[
    sizeof(emitted_context_v3_prefix) ==
            offsetof(psp_emitted_context, address_classifier_opaque)
        ? 1
        : -1];
typedef char emitted_lease_v3_prefix_is_stable[
    offsetof(psp_emitted_lease, guest_address) ==
            offsetof(psp_emitted_lease, authorized_size) + sizeof(uint32_t)
        ? 1
        : -1];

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

static psp_emitted_result classify_identity(
    void* opaque, uint32_t address, uint32_t size,
    psp_emitted_privilege privilege, uint32_t* canonical_address) {
  const uint32_t* limit = (const uint32_t*)opaque;
  if (limit == 0 || canonical_address == 0 || size == 0 ||
      (privilege != PSP_EMITTED_PRIVILEGE_USER &&
       privilege != PSP_EMITTED_PRIVILEGE_KERNEL)) {
    return PSP_EMITTED_ERROR;
  }
  if (size > *limit || address > *limit - size) {
    return PSP_EMITTED_DEOPT;
  }
  *canonical_address = address;
  return PSP_EMITTED_FAST;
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
  uint64_t address_epoch = 1;
  uint32_t value = 0;
  uint32_t address_limit = 64;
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
      .barrier_reason_count = PSP_EMITTED_BARRIER_REASON_COUNT,
      .address_classifier_opaque = &address_limit,
      .classify_address = classify_identity,
      .address_epoch = &address_epoch};
  psp_emitted_site site = {&context, 11,   line, &dirty, &age, &clock,
                           &generation, 7, 0,    64,     0,    0, {0, 0}};
  psp_emitted_block block = {0};
  psp_emitted_lease lease = {0};
  psp_emitted_span span = {0};

  if (psp_emitted_classify_span(&context, 4, 4, 64,
                                PSP_EMITTED_PRIVILEGE_USER, &span) !=
          PSP_EMITTED_FAST ||
      psp_emitted_site_store_u32(&context, &site, &span, 0,
                                 UINT32_C(0x44332211)) !=
          PSP_EMITTED_FAST ||
      psp_emitted_site_load_u32(&context, &site, &span, 0, &value) !=
          PSP_EMITTED_FAST ||
      value != UINT32_C(0x44332211) || dirty != 1 || fast_hits != 2 ||
      guard_misses != 0 || generation_rejects != 0) {
    return 1;
  }
  if (psp_emitted_block_begin(&context, 0, &span, &block) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, &span,
                                  PSP_EMITTED_ACCESS_DATA, &lease) !=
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
  if (psp_emitted_site_load_u32(&context, &site, &span, 0, 0) !=
      PSP_EMITTED_ERROR) {
    return 4;
  }
  context.abi_version = 0;
  if (psp_emitted_site_load_u32(&context, &site, &span, 0, &value) !=
      PSP_EMITTED_ERROR) {
    return 5;
  }
  context.abi_version = PSP_EMITTED_ABI_VERSION;
  site.cpu = 2;
  if (psp_emitted_site_load_u32(&context, &site, &span, 0, &value) !=
      PSP_EMITTED_ERROR) {
    return 6;
  }
  return 0;
}
