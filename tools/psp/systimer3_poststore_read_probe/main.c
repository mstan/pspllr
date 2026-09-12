#include <stdint.h>
#include <stddef.h>
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include "build_id.h"

PSP_MODULE_INFO("psprecomp_st3post", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START, 1, 0);

#define SYSTIMER3_ADDRESS 0xBC500030u
#define RECORD_END_MAGIC 0x31525453u
#define STRUCTURAL_CHECKSUM_OFFSET 320u
#define RECORD_SIZE_BYTES 332u
#define FATAL_MODULE_UID 1u

int module_start(SceSize args, void *argp);
typedef struct systimer3PoststoreReadRecord {
    unsigned char magic[8]; uint32_t schema_version; uint32_t payload_version;
    unsigned char source_bundle_sha256[64]; unsigned char sequence_words_sha256[64]; unsigned char trace_profile_sha256[64];
    int32_t module_uid; uint32_t read_address; uint32_t completed_phase; uint32_t fatal_stage;
    uint32_t entry_status; uint32_t entry_cause; uint32_t entry_interrupt_latch;
    uint32_t snapshot_data; uint32_t snapshot_numerator; uint32_t snapshot_denominator; uint32_t poststore_data;
    uint32_t restore_data_readback; uint32_t restore_numerator_readback; uint32_t restore_denominator_readback; uint32_t final_data;
    uint32_t final_status; uint32_t final_cause; uint32_t final_interrupt_latch;
    uint32_t reserved[10]; uint32_t structural_checksum; uint32_t record_size; uint32_t end_magic;
} systimer3PoststoreReadRecord;
_Static_assert(sizeof(systimer3PoststoreReadRecord) == RECORD_SIZE_BYTES, "record layout changed");
_Static_assert(offsetof(systimer3PoststoreReadRecord, structural_checksum) == STRUCTURAL_CHECKSUM_OFFSET, "checksum offset changed");

extern void psprecomp_systimer3_poststore_read_leaf(systimer3PoststoreReadRecord *record);
static systimer3PoststoreReadRecord record;
static void copy_bytes(unsigned char *destination, const unsigned char *source, uint32_t size) { uint32_t index; for (index = 0; index < size; ++index) destination[index] = source[index]; }
static void clear_record(void) { uint32_t *words = (uint32_t *)&record; uint32_t index; for (index = 0; index < sizeof(record) / sizeof(uint32_t); ++index) words[index] = 0u; }
static uint32_t structural_checksum(const systimer3PoststoreReadRecord *value) {
    const unsigned char *bytes = (const unsigned char *)value; uint32_t hash = 2166136261u; uint32_t index;
    for (index = 0; index < sizeof(*value); ++index) { unsigned char byte = (index >= STRUCTURAL_CHECKSUM_OFFSET && index < STRUCTURAL_CHECKSUM_OFFSET + 4u) ? 0u : bytes[index]; hash ^= byte; hash *= 16777619u; }
    return hash;
}
static void initialize_record(void) {
    static const unsigned char magic[8] = {'P','S','P','S','3','P','R','1'};
    static const unsigned char source_hash[65] = PSPRECOMP_SYSTIMER3_POSTSTORE_READ_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[65] = PSPRECOMP_SYSTIMER3_POSTSTORE_READ_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[65] = PSPRECOMP_SYSTIMER3_POSTSTORE_READ_TRACE_PROFILE_SHA256;
    clear_record(); copy_bytes(record.magic, magic, sizeof(record.magic)); record.schema_version = 1u;
    record.payload_version = PSPRECOMP_SYSTIMER3_POSTSTORE_READ_PAYLOAD_VERSION_NUMBER;
    copy_bytes(record.source_bundle_sha256, source_hash, 64u); copy_bytes(record.sequence_words_sha256, sequence_hash, 64u); copy_bytes(record.trace_profile_sha256, profile_hash, 64u);
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start); record.read_address = SYSTIMER3_ADDRESS;
    record.record_size = sizeof(record); record.end_magic = RECORD_END_MAGIC;
}
int module_start(SceSize args, void *argp) {
    int descriptor, written, closed; (void)args; (void)argp; initialize_record();
    if (record.module_uid < 0) { record.fatal_stage = FATAL_MODULE_UID; record.structural_checksum = structural_checksum(&record); return record.module_uid; }
    psprecomp_systimer3_poststore_read_leaf(&record); record.structural_checksum = structural_checksum(&record);
    descriptor = sceIoOpen("host0:/psprecomp_systimer3_poststore_read_v1.bin", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) return descriptor;
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) return written < 0 ? written : -1;
    return closed < 0 ? closed : 0;
}
int module_stop(SceSize args, void *argp) { (void)args; (void)argp; return 0; }
