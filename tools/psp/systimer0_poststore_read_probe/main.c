#include <stddef.h>
#include <stdint.h>
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include "build_id.h"

PSP_MODULE_INFO("psprecomp_st0post", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START, 1, 0);
#define SYSTIMER0_BASE_ADDRESS 0xBC500000u
#define RECORD_END_MAGIC 0x31525453u
#define STRUCTURAL_CHECKSUM_OFFSET 312u
#define RECORD_SIZE_BYTES 324u
#define FATAL_MODULE_UID 1u
int module_start(SceSize args, void *argp);
typedef struct Systimer0PoststoreReadRecord {
    unsigned char magic[8]; uint32_t schema_version; uint32_t payload_version;
    unsigned char source_bundle_sha256[64]; unsigned char sequence_words_sha256[64]; unsigned char trace_profile_sha256[64];
    int32_t module_uid; uint32_t base_address; uint32_t completed_phase; uint32_t fatal_stage;
    uint32_t entry_status; uint32_t entry_cause; uint32_t entry_interrupt_latch;
    uint32_t original_at_0; uint32_t original_at_8; uint32_t original_at_c;
    uint32_t stored_at_0; uint32_t stored_at_8; uint32_t stored_at_c; uint32_t post_store_read_at_0;
    uint32_t restore_attempt_at_0; uint32_t restore_readback_at_0; uint32_t restore_attempt_at_8; uint32_t restore_readback_at_8; uint32_t restore_attempt_at_c; uint32_t restore_readback_at_c;
    uint32_t post_restore_at_0; uint32_t post_restore_at_8; uint32_t post_restore_at_c;
    uint32_t final_status; uint32_t final_cause; uint32_t final_interrupt_latch;
    uint32_t structural_checksum; uint32_t record_size; uint32_t end_magic;
} Systimer0PoststoreReadRecord;
_Static_assert(sizeof(Systimer0PoststoreReadRecord) == RECORD_SIZE_BYTES, "record layout changed");
_Static_assert(offsetof(Systimer0PoststoreReadRecord, structural_checksum) == STRUCTURAL_CHECKSUM_OFFSET, "checksum offset changed");
extern void psprecomp_systimer0_poststore_read_leaf(Systimer0PoststoreReadRecord *record);
static Systimer0PoststoreReadRecord record;
static void copy_bytes(unsigned char *destination, const unsigned char *source, uint32_t size) { uint32_t index; for (index = 0; index < size; ++index) destination[index] = source[index]; }
static void clear_record(void) { uint32_t *words = (uint32_t *)&record; uint32_t index; for (index = 0; index < sizeof(record) / sizeof(uint32_t); ++index) words[index] = 0u; }
static uint32_t structural_checksum(const Systimer0PoststoreReadRecord *value) { const unsigned char *bytes = (const unsigned char *)value; uint32_t hash = 2166136261u; uint32_t index; for (index = 0; index < sizeof(*value); ++index) { unsigned char byte = (index >= STRUCTURAL_CHECKSUM_OFFSET && index < STRUCTURAL_CHECKSUM_OFFSET + 4u) ? 0u : bytes[index]; hash ^= byte; hash *= 16777619u; } return hash; }
static void initialize_record(void) {
    static const unsigned char magic[8] = {'P','S','P','S','0','P','R','1'};
    static const unsigned char source_hash[65] = PSPRECOMP_SYSTIMER0_POSTSTORE_READ_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] = PSPRECOMP_SYSTIMER0_POSTSTORE_READ_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] = PSPRECOMP_SYSTIMER0_POSTSTORE_READ_TRACE_PROFILE_SHA256;
    clear_record(); copy_bytes(record.magic, magic, sizeof(record.magic)); record.schema_version = 1u; record.payload_version = PSPRECOMP_SYSTIMER0_POSTSTORE_READ_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64u); copy_bytes(record.sequence_words_sha256, sequence_hash, 64u); copy_bytes(record.trace_profile_sha256, profile_hash, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start); record.base_address = SYSTIMER0_BASE_ADDRESS; record.record_size = sizeof(record); record.end_magic = RECORD_END_MAGIC;
}
int module_start(SceSize args, void *argp) {
    int descriptor, written, closed; (void)args; (void)argp; initialize_record();
    if (record.module_uid < 0) { record.fatal_stage = FATAL_MODULE_UID; record.structural_checksum = structural_checksum(&record); return record.module_uid; }
    psprecomp_systimer0_poststore_read_leaf(&record); record.structural_checksum = structural_checksum(&record);
    descriptor = sceIoOpen("host0:/psprecomp_systimer0_poststore_read_v1.bin", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return descriptor;
    written = sceIoWrite(descriptor, &record, sizeof(record)); closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) return written < 0 ? written : -1;
    return closed < 0 ? closed : 0;
}
int module_stop(SceSize args, void *argp) { (void)args; (void)argp; return 0; }
