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
  uint32_t value = 0;
  psp_emitted_context context = {
      0, 11, unexpected_load, unexpected_store, &fast_hits, &guard_misses,
      &generation_rejects, PSP_EMITTED_ABI_VERSION, 64};
  psp_emitted_site site = {&context, 11,   line, &dirty, &age, &clock,
                           &generation, 7, 0,    64,     0,    0, {0, 0}};

  if (psp_emitted_store_u32(&context, &site, 4, UINT32_C(0x44332211)) !=
          PSP_EMITTED_FAST ||
      psp_emitted_load_u32(&context, &site, 4, &value) != PSP_EMITTED_FAST ||
      value != UINT32_C(0x44332211) || dirty != 1 || fast_hits != 2 ||
      guard_misses != 0 || generation_rejects != 0) {
    return 1;
  }
  if (psp_emitted_load_u32(&context, &site, 4, 0) != PSP_EMITTED_ERROR) {
    return 2;
  }
  context.abi_version = 0;
  if (psp_emitted_load_u32(&context, &site, 4, &value) != PSP_EMITTED_ERROR) {
    return 3;
  }
  context.abi_version = PSP_EMITTED_ABI_VERSION;
  site.cpu = 2;
  if (psp_emitted_load_u32(&context, &site, 4, &value) != PSP_EMITTED_ERROR) {
    return 4;
  }
  return 0;
}
