#ifndef PSPRECOMP_COMPILED_PROGRAM_H
#define PSPRECOMP_COMPILED_PROGRAM_H

#include "compiled_runtime.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION UINT32_C(1)
#define PSPRECOMP_COMPILED_SUCCESSOR_ABI_VERSION UINT32_C(1)

typedef struct PspCompiledGuestSpanV1 {
  uint32_t begin;
  uint32_t end;
} PspCompiledGuestSpanV1;

/*
 * A manifest entry binds an opaque integer ID to the exact immutable block
 * descriptor used by generated code. It deliberately carries no host
 * function address. Invocation authority remains in a generated integer
 * switch outside the registry.
 */
typedef struct PspCompiledManifestEntryV1 {
  uint32_t implementation_id;
  uint32_t reserved;
  const PspCompiledBlockV1* block;
} PspCompiledManifestEntryV1;

typedef struct PspCompiledArtifactManifestV1 {
  const char* artifact_id;
  uint32_t profile;
  uint32_t span_count;
  const PspCompiledGuestSpanV1* spans;
  uint32_t entry_count;
  uint32_t reserved;
  const PspCompiledManifestEntryV1* entries;
} PspCompiledArtifactManifestV1;

typedef struct PspCompiledProgramManifestV1 {
  uint32_t abi_version;
  uint32_t struct_size;
  uint32_t artifact_count;
  uint32_t reserved;
  const PspCompiledArtifactManifestV1* artifacts;
} PspCompiledProgramManifestV1;

/*
 * Static successors remain data-only integer pairs. Runtime import seals them
 * to exact registry-owned source/target artifacts and target frontiers before
 * any provenance transition is possible.
 */
typedef struct PspCompiledSuccessorEntryV1 {
  uint32_t source_implementation_id;
  uint32_t target_implementation_id;
  uint32_t reserved0;
  uint32_t reserved1;
} PspCompiledSuccessorEntryV1;

typedef struct PspCompiledSuccessorManifestV1 {
  uint32_t abi_version;
  uint32_t struct_size;
  uint32_t binding_count;
  uint32_t reserved;
  const PspCompiledSuccessorEntryV1* bindings;
} PspCompiledSuccessorManifestV1;

typedef enum PspCompiledInvokeStatus {
  PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID = 0,
  PSPRECOMP_COMPILED_INVOKE_DISPATCHED = 1,
  PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT = 2
} PspCompiledInvokeStatus;

#ifdef __cplusplus
}
#endif

#if defined(__cplusplus)
#define PSPRECOMP_PROGRAM_STATIC_ASSERT(condition, message) \
  static_assert(condition, message)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define PSPRECOMP_PROGRAM_STATIC_ASSERT(condition, message) \
  _Static_assert(condition, message)
#else
#define PSPRECOMP_PROGRAM_STATIC_ASSERT(condition, message)
#endif

PSPRECOMP_PROGRAM_STATIC_ASSERT(sizeof(PspCompiledGuestSpanV1) == 8,
                                "compiled guest span ABI drift");
PSPRECOMP_PROGRAM_STATIC_ASSERT(sizeof(PspCompiledSuccessorEntryV1) == 16,
                                "compiled successor entry ABI drift");
PSPRECOMP_PROGRAM_STATIC_ASSERT(PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID == 0,
                                "compiled invoke status drift");
PSPRECOMP_PROGRAM_STATIC_ASSERT(PSPRECOMP_COMPILED_INVOKE_DISPATCHED == 1,
                                "compiled invoke status drift");
PSPRECOMP_PROGRAM_STATIC_ASSERT(
    PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT == 2,
    "compiled invoke status drift");

#undef PSPRECOMP_PROGRAM_STATIC_ASSERT

#endif
