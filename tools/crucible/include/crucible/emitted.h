#ifndef PSP_CRUCIBLE_EMITTED_H
#define PSP_CRUCIBLE_EMITTED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSP_EMITTED_ABI_VERSION UINT32_C(4)

typedef enum psp_emitted_result {
  PSP_EMITTED_FAST = 0,
  PSP_EMITTED_REPLAYED = 1,
  PSP_EMITTED_DEOPT = 2,
  PSP_EMITTED_ERROR = 3
} psp_emitted_result;

typedef enum psp_emitted_barrier_reason {
  PSP_EMITTED_BARRIER_DISPATCHER_EXIT = 0,
  PSP_EMITTED_BARRIER_GUEST_CALL = 1,
  PSP_EMITTED_BARRIER_SCHEDULED_EVENT = 2,
  PSP_EMITTED_BARRIER_INTERRUPT_ADMISSION = 3,
  PSP_EMITTED_BARRIER_CACHE_OPERATION = 4,
  PSP_EMITTED_BARRIER_MAPPING_MUTATION = 5,
  PSP_EMITTED_BARRIER_DEVICE_ACTION = 6,
  PSP_EMITTED_BARRIER_CORE_HANDOFF = 7,
  PSP_EMITTED_BARRIER_SLOW_PATH = 8,
  PSP_EMITTED_BARRIER_REASON_COUNT = 9
} psp_emitted_barrier_reason;

typedef enum psp_emitted_privilege {
  PSP_EMITTED_PRIVILEGE_USER = 0,
  PSP_EMITTED_PRIVILEGE_KERNEL = 1
} psp_emitted_privilege;

typedef enum psp_emitted_access_kind {
  PSP_EMITTED_ACCESS_DATA = 0,
  PSP_EMITTED_ACCESS_INSTRUCTION_FETCH = 1
} psp_emitted_access_kind;

typedef struct psp_emitted_site {
  const struct psp_emitted_context* owner;
  uint64_t owner_cookie;
  uint8_t* line_bytes;
  uint8_t* dirty;
  uint64_t* age;
  uint64_t* clock;
  uint64_t* set_generation;
  uint64_t generation;
  uint32_t line_number;
  uint32_t line_size;
  uint8_t cpu;
  uint8_t cache_kind;
  uint8_t reserved[2];
} psp_emitted_site;

struct psp_emitted_context;
typedef psp_emitted_result (*psp_emitted_classify_address_fn)(
    void*, uint32_t, uint32_t, psp_emitted_privilege, uint32_t*);
typedef psp_emitted_result (*psp_emitted_slow_load_fn)(
    struct psp_emitted_context*, psp_emitted_site*, uint32_t, uint32_t,
    uint32_t*);
typedef psp_emitted_result (*psp_emitted_slow_store_fn)(
    struct psp_emitted_context*, psp_emitted_site*, uint32_t, uint32_t,
    uint32_t);

typedef struct psp_emitted_context {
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
  uint8_t* active_block_core;
  const struct psp_emitted_context* barrier_owner;
  uint64_t* barrier_reason_counts;
  uint32_t barrier_reason_count;
  void* address_classifier_opaque;
  psp_emitted_classify_address_fn classify_address;
  uint64_t* address_epoch;
} psp_emitted_context;

typedef struct psp_emitted_span {
  const psp_emitted_context* owner;
  uint64_t owner_cookie;
  uint32_t guest_address;
  uint32_t canonical_address;
  uint32_t size;
  uint32_t line_size;
  uint64_t address_epoch;
  uint8_t privilege;
  uint8_t reserved[3];
} psp_emitted_span;

/*
 * A block lease is valid only while the runtime grants this context exclusive
 * cooperative-dispatch ownership. Device work, another CPU, cache operations,
 * scheduler events, and every slow/mapping path must end the active token
 * before effects. Any non-FAST authorization/access result is terminal for
 * the generated invocation; the dispatcher replays the faulting instruction
 * after the complete guest CPU state has been synchronized.
 *
 * Authorization copies an already-resident site's mapping after checking its
 * per-set generation once. The psp_emitted_block_* accessors retain dynamic
 * range/line and active-token checks on every access. The more restricted
 * psp_emitted_lease_* accessors below deliberately omit those checks as well
 * as the generation reload; they are valid only under their lexical-dominance
 * and no-intervening-event contract. No entry-time fill is allowed because an
 * earlier guest branch or exception might make that memory instruction
 * unreachable.
 */
typedef struct psp_emitted_block {
  psp_emitted_context* context;
  uint64_t owner_cookie;
  uint64_t token;
  psp_emitted_span span;
  uint8_t active;
  uint8_t core;
  uint8_t reserved[6];
} psp_emitted_block;

typedef struct psp_emitted_lease {
  const psp_emitted_context* owner;
  uint64_t owner_cookie;
  uint64_t block_token;
  uint8_t* line_bytes;
  uint8_t* dirty;
  uint64_t* age;
  uint64_t* clock;
  uint64_t* block_fast_hits;
  uint32_t line_number;
  uint32_t line_size;
  uint32_t line_offset;
  uint32_t authorized_size;
  uint32_t guest_address;
  uint32_t canonical_address;
  uint8_t access_kind;
  uint8_t reserved[3];
} psp_emitted_lease;

/* Diagnostic counters saturate; they never wrap into false evidence. */
static inline void psp_emitted_increment_metric(uint64_t* value) {
  if (value != 0 && *value != UINT64_MAX) {
    ++*value;
  }
}

static inline int psp_emitted_same_line(const psp_emitted_site* site,
                                        uint32_t address, uint32_t size) {
  return site != 0 && site->line_size != 0 && size != 0 &&
         size <= site->line_size &&
         address % site->line_size <= site->line_size - size;
}

static inline int psp_emitted_site_hits(const psp_emitted_context* context,
                                        const psp_emitted_site* site,
                                        uint32_t address) {
  (void)context;
  return context != 0 && site != 0 && site->owner == context &&
         context->owner_cookie != 0 &&
         site->owner_cookie == context->owner_cookie && site->line_size != 0 &&
         site->cpu <= 1 && site->cache_kind <= 1 && site->line_bytes != 0 &&
         site->dirty != 0 && site->age != 0 && site->clock != 0 &&
         site->set_generation != 0 &&
         site->line_number == address / site->line_size && site->generation != 0 &&
         *site->set_generation != 0 &&
         site->generation == *site->set_generation;
}

static inline int psp_emitted_context_supports_classifier(
    const psp_emitted_context* context) {
  return context != 0 && context->abi_version == PSP_EMITTED_ABI_VERSION &&
         context->owner_cookie != 0 && context->address_limit != 0 &&
         context->address_classifier_opaque != 0 &&
         context->classify_address != 0 && context->address_epoch != 0 &&
         *context->address_epoch != 0;
}

static inline int psp_emitted_context_supports_blocks(
    const psp_emitted_context* context) {
  return psp_emitted_context_supports_classifier(context) &&
         context->active_block_token != 0 &&
         context->next_block_token != 0 && context->block_entries != 0 &&
         context->block_authorizations != 0 && context->block_fast_hits != 0 &&
         context->block_deopts != 0 && context->block_revocations != 0 &&
         context->active_block_core != 0;
}

/*
 * Classification is deliberately separate from block begin. A region,
 * privilege, alias, wrap, or backing-range rejection therefore cannot create
 * or revoke a token or perturb lease evidence. Generated code must not place a
 * call, event check, mapping operation, privilege change, or core handoff
 * between a successful classification and the immediately following begin.
 */
static inline psp_emitted_result psp_emitted_classify_span(
    psp_emitted_context* context, uint32_t guest_address, uint32_t size,
    uint32_t line_size, psp_emitted_privilege privilege,
    psp_emitted_span* span) {
  uint32_t canonical_address = UINT32_MAX;
  uint64_t address_epoch;
  psp_emitted_result result;
  if (!psp_emitted_context_supports_classifier(context) || span == 0 ||
      size == 0 || line_size == 0 || (line_size & (line_size - 1)) != 0 ||
      (privilege != PSP_EMITTED_PRIVILEGE_USER &&
       privilege != PSP_EMITTED_PRIVILEGE_KERNEL)) {
    return PSP_EMITTED_ERROR;
  }
  if (guest_address > UINT32_MAX - (size - 1)) {
    return PSP_EMITTED_DEOPT;
  }
  if (context->active_block_token == 0 ||
      context->active_block_core == 0 ||
      *context->active_block_token != 0 ||
      *context->active_block_core != UINT8_MAX) {
    return PSP_EMITTED_ERROR;
  }
  address_epoch = *context->address_epoch;
  if (address_epoch == UINT64_MAX) {
    return PSP_EMITTED_ERROR;
  }
  result = context->classify_address(context->address_classifier_opaque,
                                     guest_address, size, privilege,
                                     &canonical_address);
  if (result != PSP_EMITTED_FAST) {
    return result == PSP_EMITTED_DEOPT ? PSP_EMITTED_DEOPT
                                      : PSP_EMITTED_ERROR;
  }
  if (*context->address_epoch != address_epoch) {
    return PSP_EMITTED_ERROR;
  }
  if (size > context->address_limit ||
      canonical_address > context->address_limit - size) {
    return PSP_EMITTED_ERROR;
  }
  if (size > line_size ||
      canonical_address % line_size > line_size - size) {
    return PSP_EMITTED_DEOPT;
  }
  span->owner = context;
  span->owner_cookie = context->owner_cookie;
  span->guest_address = guest_address;
  span->canonical_address = canonical_address;
  span->size = size;
  span->line_size = line_size;
  span->address_epoch = address_epoch;
  span->privilege = (uint8_t)privilege;
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_revalidate_span(
    psp_emitted_context* context, const psp_emitted_span* span) {
  uint32_t canonical_address = UINT32_MAX;
  psp_emitted_result result;
  if (!psp_emitted_context_supports_classifier(context) || span == 0 ||
      span->owner != context || span->owner_cookie != context->owner_cookie ||
      span->size == 0 || span->line_size == 0 ||
      (span->line_size & (span->line_size - 1)) != 0 ||
      span->privilege > (uint8_t)PSP_EMITTED_PRIVILEGE_KERNEL ||
      span->guest_address > UINT32_MAX - (span->size - 1) ||
      *context->address_epoch == UINT64_MAX ||
      span->address_epoch != *context->address_epoch) {
    return PSP_EMITTED_ERROR;
  }
  result = context->classify_address(
      context->address_classifier_opaque, span->guest_address, span->size,
      (psp_emitted_privilege)span->privilege, &canonical_address);
  if (result != PSP_EMITTED_FAST ||
      span->address_epoch != *context->address_epoch ||
      canonical_address != span->canonical_address ||
      span->size > context->address_limit ||
      canonical_address > context->address_limit - span->size ||
      span->size > span->line_size ||
      canonical_address % span->line_size > span->line_size - span->size) {
    return PSP_EMITTED_ERROR;
  }
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_context_revoke_block(
    psp_emitted_context* context) {
  if (psp_emitted_context_supports_blocks(context) &&
      *context->active_block_token != 0) {
    *context->active_block_token = 0;
    *context->active_block_core = UINT8_MAX;
    if (*context->block_revocations == UINT64_MAX) {
      return PSP_EMITTED_ERROR;
    }
    ++*context->block_revocations;
  } else if (psp_emitted_context_supports_blocks(context)) {
    *context->active_block_core = UINT8_MAX;
  } else {
    return PSP_EMITTED_ERROR;
  }
  return PSP_EMITTED_FAST;
}

static inline int psp_emitted_context_supports_barriers(
    const psp_emitted_context* context) {
  return psp_emitted_context_supports_blocks(context) &&
         context->barrier_owner == context &&
         context->barrier_reason_counts != 0 &&
         context->barrier_reason_count == PSP_EMITTED_BARRIER_REASON_COUNT;
}

/*
 * Runtime boundaries use this operation before their effects. A malformed
 * context or reason still revokes any structurally reachable active token,
 * then fails closed without attributing the boundary to a valid reason.
 */
static inline psp_emitted_result psp_emitted_context_barrier(
    psp_emitted_context* context, psp_emitted_barrier_reason reason) {
  uint64_t* count;
  psp_emitted_result revoked;
  if (context == 0 || reason < PSP_EMITTED_BARRIER_DISPATCHER_EXIT ||
      reason >= PSP_EMITTED_BARRIER_REASON_COUNT ||
      !psp_emitted_context_supports_barriers(context)) {
    psp_emitted_context_revoke_block(context);
    return PSP_EMITTED_ERROR;
  }
  if (*context->address_epoch >= UINT64_MAX - 1) {
    *context->address_epoch = UINT64_MAX;
    (void)psp_emitted_context_revoke_block(context);
    return PSP_EMITTED_ERROR;
  }
  ++*context->address_epoch;
  count = &context->barrier_reason_counts[(uint32_t)reason];
  revoked = psp_emitted_context_revoke_block(context);
  if (revoked != PSP_EMITTED_FAST) {
    return PSP_EMITTED_ERROR;
  }
  if (*count == UINT64_MAX) {
    return PSP_EMITTED_ERROR;
  }
  ++*count;
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_block_begin(
    psp_emitted_context* context, uint8_t core,
    const psp_emitted_span* span, psp_emitted_block* block) {
  uint64_t token;
  if (!psp_emitted_context_supports_blocks(context) || block == 0 ||
      core > 1 || psp_emitted_revalidate_span(context, span) !=
                      PSP_EMITTED_FAST) {
    return PSP_EMITTED_ERROR;
  }
  if (*context->active_block_token != 0) {
    psp_emitted_context_revoke_block(context);
    return PSP_EMITTED_ERROR;
  }
  if (*context->active_block_core != UINT8_MAX) {
    return PSP_EMITTED_ERROR;
  }
  if (*context->next_block_token == 0 ||
      *context->next_block_token == UINT64_MAX) {
    return PSP_EMITTED_ERROR;
  }
  token = *context->next_block_token;
  *context->next_block_token = token + 1;
  *context->active_block_token = token;
  *context->active_block_core = core;
  block->context = context;
  block->owner_cookie = context->owner_cookie;
  block->token = token;
  block->span = *span;
  block->active = 1;
  block->core = core;
  psp_emitted_increment_metric(context->block_entries);
  return PSP_EMITTED_FAST;
}

static inline void psp_emitted_block_release(psp_emitted_block* block) {
  psp_emitted_context* context;
  if (block == 0 || block->active == 0) {
    return;
  }
  context = block->context;
  if (psp_emitted_context_supports_blocks(context)) {
    if (block->owner_cookie == context->owner_cookie &&
        *context->active_block_token == block->token) {
      *context->active_block_token = 0;
      *context->active_block_core = UINT8_MAX;
    } else {
      psp_emitted_context_revoke_block(context);
    }
  }
  block->active = 0;
  block->token = 0;
}

static inline psp_emitted_result psp_emitted_block_exit(
    psp_emitted_block* block, psp_emitted_result result) {
  psp_emitted_context* context = block != 0 ? block->context : 0;
  if (psp_emitted_context_supports_blocks(context) && block != 0) {
    if (result == PSP_EMITTED_DEOPT) {
      psp_emitted_increment_metric(context->block_deopts);
    }
    psp_emitted_context_revoke_block(context);
  }
  psp_emitted_block_release(block);
  return result;
}

/*
 * Generated code uses the block form when a barrier terminates an authorized
 * lease segment. Unlike a context barrier, a duplicate or forged block is an
 * ownership error; it revokes any real token reachable through the context
 * and does not increment a reason counter.
 */
static inline psp_emitted_result psp_emitted_block_barrier(
    psp_emitted_block* block, psp_emitted_barrier_reason reason) {
  psp_emitted_context* context = block != 0 ? block->context : 0;
  if (block == 0 || block->active == 0 ||
      !psp_emitted_context_supports_barriers(context) ||
      block->owner_cookie != context->owner_cookie || block->token == 0 ||
      *context->active_block_token != block->token) {
    psp_emitted_context_revoke_block(context);
    if (block != 0) {
      block->active = 0;
      block->token = 0;
    }
    return PSP_EMITTED_ERROR;
  }
  if (psp_emitted_context_barrier(context, reason) != PSP_EMITTED_FAST) {
    block->active = 0;
    block->token = 0;
    return PSP_EMITTED_ERROR;
  }
  block->active = 0;
  block->token = 0;
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_block_authorize(
    psp_emitted_block* block, const psp_emitted_site* site,
    const psp_emitted_span* span, psp_emitted_access_kind access_kind,
    psp_emitted_lease* lease) {
  psp_emitted_context* context;
  uint32_t guest_address;
  uint32_t canonical_address;
  uint32_t size;
  if (block == 0) {
    return PSP_EMITTED_ERROR;
  }
  if (lease == 0 || site == 0 || span == 0 || block->active == 0) {
    return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);
  }
  context = block->context;
  guest_address = span->guest_address;
  canonical_address = span->canonical_address;
  size = span->size;
  if (!psp_emitted_context_supports_blocks(context) ||
      block->owner_cookie != context->owner_cookie || block->token == 0 ||
      *context->active_block_token != block->token ||
      *context->active_block_core != block->core || size == 0 ||
      psp_emitted_revalidate_span(context, span) != PSP_EMITTED_FAST ||
      guest_address > UINT32_MAX - (size - 1) ||
      size > context->address_limit ||
      canonical_address > context->address_limit - size ||
      (access_kind != PSP_EMITTED_ACCESS_DATA &&
       access_kind != PSP_EMITTED_ACCESS_INSTRUCTION_FETCH)) {
    return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);
  }
  if (site->owner != context || site->owner_cookie != context->owner_cookie ||
      site->cpu > 1 || site->cpu != block->core || site->cache_kind > 1 ||
      site->cache_kind !=
          (uint8_t)(access_kind == PSP_EMITTED_ACCESS_INSTRUCTION_FETCH) ||
      site->line_size == 0 || site->line_size != span->line_size) {
    return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);
  }
  if (!psp_emitted_same_line(site, canonical_address, size) ||
      !psp_emitted_site_hits(context, site, canonical_address)) {
    if (site->owner == context && site->owner_cookie == context->owner_cookie &&
        site->line_size != 0 &&
        site->line_number == canonical_address / site->line_size &&
        site->set_generation != 0 &&
        (site->generation == 0 || *site->set_generation == 0 ||
         site->generation != *site->set_generation)) {
      psp_emitted_increment_metric(context->generation_rejects);
    }
    psp_emitted_increment_metric(context->guard_misses);
    return psp_emitted_block_exit(block, PSP_EMITTED_DEOPT);
  }
  lease->owner = context;
  lease->owner_cookie = context->owner_cookie;
  lease->block_token = block->token;
  lease->line_bytes = site->line_bytes;
  lease->dirty = site->dirty;
  lease->age = site->age;
  lease->clock = site->clock;
  lease->block_fast_hits = context->block_fast_hits;
  lease->line_number = site->line_number;
  lease->line_size = site->line_size;
  lease->line_offset = canonical_address % site->line_size;
  lease->authorized_size = size;
  lease->guest_address = guest_address;
  lease->canonical_address = canonical_address;
  lease->access_kind = (uint8_t)access_kind;
  psp_emitted_increment_metric(context->block_authorizations);
  return PSP_EMITTED_FAST;
}

static inline int psp_emitted_block_lease_identity_valid(
    const psp_emitted_block* block, const psp_emitted_lease* lease) {
  const psp_emitted_context* context;
  if (block == 0 || lease == 0) {
    return 0;
  }
  context = block->context;
  return psp_emitted_context_supports_blocks(context) &&
         block->owner_cookie == context->owner_cookie && block->token != 0 &&
         lease->owner == context && lease->owner_cookie == context->owner_cookie &&
         lease->block_token == block->token && lease->line_bytes != 0 &&
         lease->dirty != 0 && lease->age != 0 && lease->clock != 0 &&
         lease->block_fast_hits != 0 && lease->line_size != 0 &&
         lease->authorized_size != 0 &&
         lease->authorized_size <= lease->line_size &&
         lease->authorized_size <= context->address_limit &&
         lease->access_kind <= (uint8_t)PSP_EMITTED_ACCESS_INSTRUCTION_FETCH &&
         lease->line_offset <= lease->line_size - lease->authorized_size &&
         lease->guest_address <=
             UINT32_MAX - (lease->authorized_size - 1) &&
         lease->canonical_address <=
             context->address_limit - lease->authorized_size;
}

static inline int psp_emitted_block_lease_hits(
    const psp_emitted_block* block, const psp_emitted_lease* lease,
    uint32_t address, uint32_t size) {
  const psp_emitted_context* context;
  uint32_t guest_offset;
  uint32_t canonical_address;
  uint32_t offset;
  if (!psp_emitted_block_lease_identity_valid(block, lease) ||
      block->active == 0 || size == 0 || size > lease->authorized_size) {
    return 0;
  }
  context = block->context;
  if (address < lease->guest_address ||
      address - lease->guest_address > lease->authorized_size - size) {
    return 0;
  }
  guest_offset = address - lease->guest_address;
  canonical_address = lease->canonical_address + guest_offset;
  offset = canonical_address % lease->line_size;
  return *context->active_block_token == block->token && size != 0 &&
         *context->active_block_core == block->core &&
         size <= lease->line_size &&
         size <= lease->authorized_size &&
         size <= context->address_limit &&
         canonical_address <= context->address_limit - size &&
         canonical_address / lease->line_size == lease->line_number &&
         offset >= lease->line_offset &&
         offset - lease->line_offset <= lease->authorized_size - size;
}

static inline psp_emitted_result psp_emitted_block_load_scalar(
    psp_emitted_block* block, const psp_emitted_lease* lease,
    uint32_t address, uint32_t size, uint32_t* value) {
  uint32_t index;
  uint32_t result = 0;
  if (value == 0 || (size != 1 && size != 2 && size != 4)) {
    return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);
  }
  if (!psp_emitted_block_lease_identity_valid(block, lease)) {
    return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);
  }
  if (!psp_emitted_block_lease_hits(block, lease, address, size) ||
      *lease->clock == UINT64_MAX) {
    return psp_emitted_block_exit(block, PSP_EMITTED_DEOPT);
  }
  *lease->age = ++*lease->clock;
  for (index = 0; index < size; ++index) {
    result |=
        (uint32_t)lease->line_bytes[lease->line_offset +
                                    (address - lease->guest_address) + index]
              << (index * 8u);
  }
  *value = result;
  psp_emitted_increment_metric(block->context->block_fast_hits);
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_block_store_scalar(
    psp_emitted_block* block, const psp_emitted_lease* lease,
    uint32_t address, uint32_t size, uint32_t value) {
  uint32_t index;
  if (size != 1 && size != 2 && size != 4) {
    return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);
  }
  if (!psp_emitted_block_lease_identity_valid(block, lease)) {
    return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);
  }
  if (lease->access_kind != PSP_EMITTED_ACCESS_DATA) {
    return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);
  }
  if (!psp_emitted_block_lease_hits(block, lease, address, size) ||
      *lease->clock == UINT64_MAX) {
    return psp_emitted_block_exit(block, PSP_EMITTED_DEOPT);
  }
  *lease->age = ++*lease->clock;
  for (index = 0; index < size; ++index) {
    lease->line_bytes[lease->line_offset +
                      (address - lease->guest_address) + index] =
        (uint8_t)(value >> (index * 8u));
  }
  *lease->dirty = 1;
  psp_emitted_increment_metric(block->context->block_fast_hits);
  return PSP_EMITTED_FAST;
}

#define PSP_EMITTED_BLOCK_LOAD_TYPED(bits, type)                            \
  static inline psp_emitted_result psp_emitted_block_load_u##bits(          \
      psp_emitted_block* block, const psp_emitted_lease* lease,             \
      uint32_t address, type* value) {                                      \
    uint32_t wide = 0;                                                      \
    psp_emitted_result result;                                              \
    if (value == 0) {                                                       \
      return psp_emitted_block_exit(block, PSP_EMITTED_ERROR);              \
    }                                                                       \
    result = psp_emitted_block_load_scalar(                                 \
        block, lease, address, (uint32_t)sizeof(type), &wide);              \
    if (result == PSP_EMITTED_FAST) {                                       \
      *value = (type)wide;                                                  \
    }                                                                       \
    return result;                                                          \
  }

#define PSP_EMITTED_BLOCK_STORE_TYPED(bits, type)                           \
  static inline psp_emitted_result psp_emitted_block_store_u##bits(         \
      psp_emitted_block* block, const psp_emitted_lease* lease,             \
      uint32_t address, type value) {                                       \
    return psp_emitted_block_store_scalar(                                  \
        block, lease, address, (uint32_t)sizeof(type), (uint32_t)value);     \
  }

PSP_EMITTED_BLOCK_LOAD_TYPED(8, uint8_t)
PSP_EMITTED_BLOCK_LOAD_TYPED(16, uint16_t)
PSP_EMITTED_BLOCK_LOAD_TYPED(32, uint32_t)
PSP_EMITTED_BLOCK_STORE_TYPED(8, uint8_t)
PSP_EMITTED_BLOCK_STORE_TYPED(16, uint16_t)
PSP_EMITTED_BLOCK_STORE_TYPED(32, uint32_t)

#undef PSP_EMITTED_BLOCK_LOAD_TYPED
#undef PSP_EMITTED_BLOCK_STORE_TYPED

/*
 * Dominated accessors are for generated C only. A successful authorization
 * must lexically dominate every use, and there may be no call, event check,
 * mapping operation, or other mutation point between authorization and use.
 * The offset is relative to the authorized span. These functions deliberately
 * omit owner, token, and generation checks so the entry guard is paid once.
 * Any non-FAST result is still a mandatory block exit.
 */
static inline psp_emitted_result psp_emitted_lease_load_scalar(
    const psp_emitted_lease* lease, uint32_t offset, uint32_t size,
    uint32_t* value) {
  uint32_t index;
  uint32_t result = 0;
  if (lease == 0 || value == 0 || lease->line_bytes == 0 || lease->age == 0 ||
      lease->clock == 0 || lease->block_fast_hits == 0 ||
      (size != 1 && size != 2 && size != 4) || lease->line_size == 0 ||
      lease->authorized_size == 0 ||
      lease->authorized_size > lease->line_size ||
      lease->line_offset > lease->line_size - lease->authorized_size) {
    return PSP_EMITTED_ERROR;
  }
  if (size > lease->authorized_size ||
      offset > lease->authorized_size - size || *lease->clock == UINT64_MAX) {
    return PSP_EMITTED_DEOPT;
  }
  *lease->age = ++*lease->clock;
  for (index = 0; index < size; ++index) {
    result |= (uint32_t)lease->line_bytes[lease->line_offset + offset + index]
              << (index * 8u);
  }
  *value = result;
  psp_emitted_increment_metric(lease->block_fast_hits);
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_lease_store_scalar(
    const psp_emitted_lease* lease, uint32_t offset, uint32_t size,
    uint32_t value) {
  uint32_t index;
  if (lease == 0 || lease->line_bytes == 0 || lease->dirty == 0 ||
      lease->age == 0 || lease->clock == 0 || lease->block_fast_hits == 0 ||
      (size != 1 && size != 2 && size != 4) || lease->line_size == 0 ||
      lease->authorized_size == 0 ||
      lease->authorized_size > lease->line_size ||
      lease->line_offset > lease->line_size - lease->authorized_size ||
      lease->access_kind != PSP_EMITTED_ACCESS_DATA) {
    return PSP_EMITTED_ERROR;
  }
  if (size > lease->authorized_size ||
      offset > lease->authorized_size - size || *lease->clock == UINT64_MAX) {
    return PSP_EMITTED_DEOPT;
  }
  *lease->age = ++*lease->clock;
  for (index = 0; index < size; ++index) {
    lease->line_bytes[lease->line_offset + offset + index] =
        (uint8_t)(value >> (index * 8u));
  }
  *lease->dirty = 1;
  psp_emitted_increment_metric(lease->block_fast_hits);
  return PSP_EMITTED_FAST;
}

#define PSP_EMITTED_LEASE_LOAD_TYPED(bits, type)                            \
  static inline psp_emitted_result psp_emitted_lease_load_u##bits(          \
      const psp_emitted_lease* lease, uint32_t offset, type* value) {       \
    uint32_t wide = 0;                                                      \
    psp_emitted_result result;                                              \
    if (value == 0) return PSP_EMITTED_ERROR;                               \
    result = psp_emitted_lease_load_scalar(                                 \
        lease, offset, (uint32_t)sizeof(type), &wide);                      \
    if (result == PSP_EMITTED_FAST) *value = (type)wide;                    \
    return result;                                                          \
  }

#define PSP_EMITTED_LEASE_STORE_TYPED(bits, type)                           \
  static inline psp_emitted_result psp_emitted_lease_store_u##bits(         \
      const psp_emitted_lease* lease, uint32_t offset, type value) {        \
    return psp_emitted_lease_store_scalar(                                  \
        lease, offset, (uint32_t)sizeof(type), (uint32_t)value);            \
  }

PSP_EMITTED_LEASE_LOAD_TYPED(8, uint8_t)
PSP_EMITTED_LEASE_LOAD_TYPED(16, uint16_t)
PSP_EMITTED_LEASE_LOAD_TYPED(32, uint32_t)
PSP_EMITTED_LEASE_STORE_TYPED(8, uint8_t)
PSP_EMITTED_LEASE_STORE_TYPED(16, uint16_t)
PSP_EMITTED_LEASE_STORE_TYPED(32, uint32_t)

#undef PSP_EMITTED_LEASE_LOAD_TYPED
#undef PSP_EMITTED_LEASE_STORE_TYPED

/* Canonical-offset entry points are backend/crucible plumbing only. Generated
 * guest code must use the classified site or block APIs below. */
#ifdef PSP_EMITTED_CANONICAL_BACKEND_API
static inline psp_emitted_result psp_emitted_canonical_load_scalar(
    psp_emitted_context* context, psp_emitted_site* site, uint32_t address,
    uint32_t size, uint32_t* value) {
  uint32_t result = 0;
  uint32_t index;
  if (context == 0 || value == 0 || site == 0 || context->fast_hits == 0 ||
      context->guard_misses == 0 || context->generation_rejects == 0 ||
      context->slow_load == 0 ||
      context->abi_version != PSP_EMITTED_ABI_VERSION ||
      (size != 1 && size != 2 && size != 4)) {
    return PSP_EMITTED_ERROR;
  }
  if (context->active_block_token == 0 ||
      *context->active_block_token != 0) {
    (void)psp_emitted_context_barrier(context,
                                      PSP_EMITTED_BARRIER_SLOW_PATH);
    return PSP_EMITTED_ERROR;
  }
  if (site->owner != context || context->owner_cookie == 0 ||
      site->owner_cookie != context->owner_cookie || site->cpu > 1 ||
      site->cache_kind > 1 || site->line_size == 0) {
    return PSP_EMITTED_ERROR;
  }
  if (size > context->address_limit ||
      address > context->address_limit - size) {
    return PSP_EMITTED_ERROR;
  }
  if (!psp_emitted_same_line(site, address, size)) {
    return PSP_EMITTED_DEOPT;
  }
  if (!psp_emitted_site_hits(context, site, address)) {
    psp_emitted_increment_metric(context->guard_misses);
    if (site->line_bytes != 0 && site->set_generation != 0 &&
        site->line_number == address / site->line_size &&
        (site->generation == 0 || *site->set_generation == 0 ||
         site->generation != *site->set_generation)) {
      psp_emitted_increment_metric(context->generation_rejects);
    }
    return context->slow_load(context, site, address, size, value);
  }
  if (*site->clock == UINT64_MAX) {
    psp_emitted_increment_metric(context->guard_misses);
    return context->slow_load(context, site, address, size, value);
  }
  *site->age = ++*site->clock;
  for (index = 0; index < size; ++index) {
    result |= (uint32_t)site->line_bytes[address % site->line_size + index]
              << (index * 8u);
  }
  *value = result;
  psp_emitted_increment_metric(context->fast_hits);
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_canonical_store_scalar(
    psp_emitted_context* context, psp_emitted_site* site, uint32_t address,
    uint32_t size, uint32_t value) {
  uint32_t index;
  if (context == 0 || site == 0 || context->fast_hits == 0 ||
      context->guard_misses == 0 || context->generation_rejects == 0 ||
      context->slow_store == 0 ||
      context->abi_version != PSP_EMITTED_ABI_VERSION ||
      (size != 1 && size != 2 && size != 4)) {
    return PSP_EMITTED_ERROR;
  }
  if (context->active_block_token == 0 ||
      *context->active_block_token != 0) {
    (void)psp_emitted_context_barrier(context,
                                      PSP_EMITTED_BARRIER_SLOW_PATH);
    return PSP_EMITTED_ERROR;
  }
  if (site->owner != context || context->owner_cookie == 0 ||
      site->owner_cookie != context->owner_cookie || site->cpu > 1 ||
      site->cache_kind > 1 || site->line_size == 0) {
    return PSP_EMITTED_ERROR;
  }
  if (size > context->address_limit ||
      address > context->address_limit - size) {
    return PSP_EMITTED_ERROR;
  }
  if (!psp_emitted_same_line(site, address, size)) {
    return PSP_EMITTED_DEOPT;
  }
  if (!psp_emitted_site_hits(context, site, address)) {
    psp_emitted_increment_metric(context->guard_misses);
    if (site->line_bytes != 0 && site->set_generation != 0 &&
        site->line_number == address / site->line_size &&
        (site->generation == 0 || *site->set_generation == 0 ||
         site->generation != *site->set_generation)) {
      psp_emitted_increment_metric(context->generation_rejects);
    }
    return context->slow_store(context, site, address, size, value);
  }
  if (*site->clock == UINT64_MAX) {
    psp_emitted_increment_metric(context->guard_misses);
    return context->slow_store(context, site, address, size, value);
  }
  *site->age = ++*site->clock;
  for (index = 0; index < size; ++index) {
    site->line_bytes[address % site->line_size + index] =
        (uint8_t)(value >> (index * 8u));
  }
  *site->dirty = 1;
  psp_emitted_increment_metric(context->fast_hits);
  return PSP_EMITTED_FAST;
}

#define PSP_EMITTED_LOAD_TYPED(bits, type)                                  \
  static inline psp_emitted_result psp_emitted_canonical_load_u##bits(      \
      psp_emitted_context* context, psp_emitted_site* site,                 \
      uint32_t address, type* value) {                                      \
    uint32_t wide = 0;                                                      \
    if (value == 0) {                                                       \
      return PSP_EMITTED_ERROR;                                             \
    }                                                                       \
    psp_emitted_result result = psp_emitted_canonical_load_scalar(          \
        context, site, address, (uint32_t)sizeof(type), &wide);             \
    if (result != PSP_EMITTED_DEOPT && result != PSP_EMITTED_ERROR) {        \
      *value = (type)wide;                                                  \
    }                                                                       \
    return result;                                                          \
  }

#define PSP_EMITTED_STORE_TYPED(bits, type)                                 \
  static inline psp_emitted_result psp_emitted_canonical_store_u##bits(     \
      psp_emitted_context* context, psp_emitted_site* site,                 \
      uint32_t address, type value) {                                       \
    return psp_emitted_canonical_store_scalar(context, site, address,       \
                                    (uint32_t)sizeof(type), (uint32_t)value);\
  }

PSP_EMITTED_LOAD_TYPED(8, uint8_t)
PSP_EMITTED_LOAD_TYPED(16, uint16_t)
PSP_EMITTED_LOAD_TYPED(32, uint32_t)
PSP_EMITTED_STORE_TYPED(8, uint8_t)
PSP_EMITTED_STORE_TYPED(16, uint16_t)
PSP_EMITTED_STORE_TYPED(32, uint32_t)

#undef PSP_EMITTED_LOAD_TYPED
#undef PSP_EMITTED_STORE_TYPED
#endif

static inline psp_emitted_result psp_emitted_site_read_scalar(
    psp_emitted_context* context, psp_emitted_site* site,
    const psp_emitted_span* span, uint8_t core, uint8_t cache_kind,
    uint32_t* value) {
  uint32_t index;
  uint32_t result = 0;
  if (context == 0 || value == 0 || core > 1 || cache_kind > 1 || site == 0 ||
      site->owner != context || site->owner_cookie != context->owner_cookie ||
      site->cpu > 1 || site->cpu != core || site->cache_kind > 1 ||
      site->cache_kind != cache_kind || site->line_size == 0 ||
      site->line_bytes == 0 || site->dirty == 0 || site->age == 0 ||
      site->clock == 0 || site->set_generation == 0 || span == 0 ||
      span->line_size != site->line_size ||
      (span->size != 1 && span->size != 2 && span->size != 4) ||
      context->slow_load == 0 || context->fast_hits == 0 ||
      context->guard_misses == 0 || context->generation_rejects == 0 ||
      psp_emitted_revalidate_span(context, span) != PSP_EMITTED_FAST ||
      context->active_block_token == 0 ||
      *context->active_block_token != 0) {
    return PSP_EMITTED_ERROR;
  }
  if (!psp_emitted_same_line(site, span->canonical_address, span->size)) {
    return PSP_EMITTED_DEOPT;
  }
  if (!psp_emitted_site_hits(context, site, span->canonical_address)) {
    psp_emitted_increment_metric(context->guard_misses);
    if (site->line_bytes != 0 && site->set_generation != 0 &&
        site->line_number == span->canonical_address / site->line_size &&
        (site->generation == 0 || *site->set_generation == 0 ||
         site->generation != *site->set_generation)) {
      psp_emitted_increment_metric(context->generation_rejects);
    }
    return context->slow_load(context, site, span->canonical_address,
                              span->size, value);
  }
  if (*site->clock == UINT64_MAX) {
    psp_emitted_increment_metric(context->guard_misses);
    return context->slow_load(context, site, span->canonical_address,
                              span->size, value);
  }
  *site->age = ++*site->clock;
  for (index = 0; index < span->size; ++index) {
    result |=
        (uint32_t)site->line_bytes[span->canonical_address % site->line_size +
                                   index]
        << (index * 8u);
  }
  *value = result;
  psp_emitted_increment_metric(context->fast_hits);
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_site_load_scalar(
    psp_emitted_context* context, psp_emitted_site* site,
    const psp_emitted_span* span, uint8_t core, uint32_t* value) {
  return psp_emitted_site_read_scalar(context, site, span, core, 0, value);
}

static inline psp_emitted_result psp_emitted_site_fetch_scalar(
    psp_emitted_context* context, psp_emitted_site* site,
    const psp_emitted_span* span, uint8_t core, uint32_t* value) {
  return psp_emitted_site_read_scalar(context, site, span, core, 1, value);
}

static inline psp_emitted_result psp_emitted_site_store_scalar(
    psp_emitted_context* context, psp_emitted_site* site,
    const psp_emitted_span* span, uint8_t core, uint32_t value) {
  uint32_t index;
  if (context == 0 || core > 1 || site == 0 || site->owner != context ||
      site->owner_cookie != context->owner_cookie || site->cpu > 1 ||
      site->cpu != core || site->cache_kind != 0 || site->line_size == 0 ||
      site->line_bytes == 0 || site->dirty == 0 || site->age == 0 ||
      site->clock == 0 || site->set_generation == 0 ||
      span == 0 || span->line_size != site->line_size ||
      (span->size != 1 && span->size != 2 && span->size != 4) ||
      context->slow_store == 0 || context->fast_hits == 0 ||
      context->guard_misses == 0 || context->generation_rejects == 0 ||
      psp_emitted_revalidate_span(context, span) != PSP_EMITTED_FAST ||
      context->active_block_token == 0 ||
      *context->active_block_token != 0) {
    return PSP_EMITTED_ERROR;
  }
  if (!psp_emitted_same_line(site, span->canonical_address, span->size)) {
    return PSP_EMITTED_DEOPT;
  }
  if (!psp_emitted_site_hits(context, site, span->canonical_address)) {
    psp_emitted_increment_metric(context->guard_misses);
    if (site->line_bytes != 0 && site->set_generation != 0 &&
        site->line_number == span->canonical_address / site->line_size &&
        (site->generation == 0 || *site->set_generation == 0 ||
         site->generation != *site->set_generation)) {
      psp_emitted_increment_metric(context->generation_rejects);
    }
    return context->slow_store(context, site, span->canonical_address,
                               span->size, value);
  }
  if (*site->clock == UINT64_MAX) {
    psp_emitted_increment_metric(context->guard_misses);
    return context->slow_store(context, site, span->canonical_address,
                               span->size, value);
  }
  *site->age = ++*site->clock;
  for (index = 0; index < span->size; ++index) {
    site->line_bytes[span->canonical_address % site->line_size + index] =
        (uint8_t)(value >> (index * 8u));
  }
  *site->dirty = 1;
  psp_emitted_increment_metric(context->fast_hits);
  return PSP_EMITTED_FAST;
}

#define PSP_EMITTED_SITE_LOAD_TYPED(bits, type)                            \
  static inline psp_emitted_result psp_emitted_site_load_u##bits(          \
      psp_emitted_context* context, psp_emitted_site* site,                \
      const psp_emitted_span* span, uint8_t core, type* value) {           \
    uint32_t wide = 0;                                                     \
    psp_emitted_result result;                                             \
    if (value == 0 || span == 0 || span->size != (uint32_t)sizeof(type))   \
      return PSP_EMITTED_ERROR;                                            \
    result = psp_emitted_site_load_scalar(context, site, span, core,       \
                                          &wide);                           \
    if (result != PSP_EMITTED_DEOPT && result != PSP_EMITTED_ERROR)        \
      *value = (type)wide;                                                  \
    return result;                                                         \
  }                                                                        \
  static inline psp_emitted_result psp_emitted_site_fetch_u##bits(         \
      psp_emitted_context* context, psp_emitted_site* site,                \
      const psp_emitted_span* span, uint8_t core, type* value) {           \
    uint32_t wide = 0;                                                     \
    psp_emitted_result result;                                             \
    if (value == 0 || span == 0 || span->size != (uint32_t)sizeof(type))   \
      return PSP_EMITTED_ERROR;                                            \
    result = psp_emitted_site_fetch_scalar(context, site, span, core,      \
                                           &wide);                          \
    if (result != PSP_EMITTED_DEOPT && result != PSP_EMITTED_ERROR)        \
      *value = (type)wide;                                                  \
    return result;                                                         \
  }

#define PSP_EMITTED_SITE_STORE_TYPED(bits, type)                           \
  static inline psp_emitted_result psp_emitted_site_store_u##bits(         \
      psp_emitted_context* context, psp_emitted_site* site,                \
      const psp_emitted_span* span, uint8_t core, type value) {            \
    if (span == 0 || span->size != (uint32_t)sizeof(type))                 \
      return PSP_EMITTED_ERROR;                                            \
    return psp_emitted_site_store_scalar(context, site, span, core,        \
                                         (uint32_t)value);                  \
  }

PSP_EMITTED_SITE_LOAD_TYPED(8, uint8_t)
PSP_EMITTED_SITE_LOAD_TYPED(16, uint16_t)
PSP_EMITTED_SITE_LOAD_TYPED(32, uint32_t)
PSP_EMITTED_SITE_STORE_TYPED(8, uint8_t)
PSP_EMITTED_SITE_STORE_TYPED(16, uint16_t)
PSP_EMITTED_SITE_STORE_TYPED(32, uint32_t)

#undef PSP_EMITTED_SITE_LOAD_TYPED
#undef PSP_EMITTED_SITE_STORE_TYPED

#ifdef __cplusplus
}
#endif

#endif
