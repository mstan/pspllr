#ifndef PSP_CRUCIBLE_EMITTED_H
#define PSP_CRUCIBLE_EMITTED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSP_EMITTED_ABI_VERSION UINT32_C(1)

typedef enum psp_emitted_result {
  PSP_EMITTED_FAST = 0,
  PSP_EMITTED_REPLAYED = 1,
  PSP_EMITTED_DEOPT = 2,
  PSP_EMITTED_ERROR = 3
} psp_emitted_result;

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
  uint32_t abi_version;
  uint32_t address_limit;
} psp_emitted_context;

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

static inline psp_emitted_result psp_emitted_load_scalar(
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
    ++*context->guard_misses;
    if (site->line_bytes != 0 && site->set_generation != 0 &&
        site->line_number == address / site->line_size &&
        (site->generation == 0 || *site->set_generation == 0 ||
         site->generation != *site->set_generation)) {
      ++*context->generation_rejects;
    }
    return context->slow_load(context, site, address, size, value);
  }
  *site->age = ++*site->clock;
  for (index = 0; index < size; ++index) {
    result |= (uint32_t)site->line_bytes[address % site->line_size + index]
              << (index * 8u);
  }
  *value = result;
  ++*context->fast_hits;
  return PSP_EMITTED_FAST;
}

static inline psp_emitted_result psp_emitted_store_scalar(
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
    ++*context->guard_misses;
    if (site->line_bytes != 0 && site->set_generation != 0 &&
        site->line_number == address / site->line_size &&
        (site->generation == 0 || *site->set_generation == 0 ||
         site->generation != *site->set_generation)) {
      ++*context->generation_rejects;
    }
    return context->slow_store(context, site, address, size, value);
  }
  *site->age = ++*site->clock;
  for (index = 0; index < size; ++index) {
    site->line_bytes[address % site->line_size + index] =
        (uint8_t)(value >> (index * 8u));
  }
  *site->dirty = 1;
  ++*context->fast_hits;
  return PSP_EMITTED_FAST;
}

#define PSP_EMITTED_LOAD_TYPED(bits, type)                                  \
  static inline psp_emitted_result psp_emitted_load_u##bits(                \
      psp_emitted_context* context, psp_emitted_site* site,                 \
      uint32_t address, type* value) {                                      \
    uint32_t wide = 0;                                                      \
    if (value == 0) {                                                       \
      return PSP_EMITTED_ERROR;                                             \
    }                                                                       \
    psp_emitted_result result = psp_emitted_load_scalar(                    \
        context, site, address, (uint32_t)sizeof(type), &wide);             \
    if (result != PSP_EMITTED_DEOPT && result != PSP_EMITTED_ERROR) {        \
      *value = (type)wide;                                                  \
    }                                                                       \
    return result;                                                          \
  }

#define PSP_EMITTED_STORE_TYPED(bits, type)                                 \
  static inline psp_emitted_result psp_emitted_store_u##bits(               \
      psp_emitted_context* context, psp_emitted_site* site,                 \
      uint32_t address, type value) {                                       \
    return psp_emitted_store_scalar(context, site, address,                 \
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

#ifdef __cplusplus
}
#endif

#endif
