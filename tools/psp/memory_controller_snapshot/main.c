#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <stdint.h>
#include "build_id.h"

PSP_MODULE_INFO("psprecomp_mcsnap", PSP_MODULE_KERNEL, 1, 0);
PSP_MAIN_THREAD_ATTR(0);

#define PSPRECOMP_MCSNAP_MAGIC0 0x4D505350u
#define PSPRECOMP_MCSNAP_MAGIC1 0x31303043u
#define PSPRECOMP_MCSNAP_END_MAGIC 0x3150434Du
#define PSPRECOMP_MCSNAP_FATAL_NONE 0u
#define PSPRECOMP_MCSNAP_FATAL_OPEN 1u
#define PSPRECOMP_MCSNAP_FATAL_WRITE 2u
#define PSPRECOMP_MCSNAP_FATAL_CLOSE 3u

struct MemoryControllerSnapshotEntry {
    uint32_t address;
    uint32_t value;
};

struct MemoryControllerSnapshot {
    uint32_t snapshot_index;
    struct MemoryControllerSnapshotEntry entries[PSPRECOMP_MCSNAP_ADDRESS_COUNT];
};

struct MemoryControllerSnapshotRecord {
    uint32_t magic0;
    uint32_t magic1;
    uint32_t schema_version;
    uint32_t payload_version;
    char source_bundle_sha256[64];
    char trace_profile_sha256[64];
    char research_doc_sha256[64];
    char uofw_memoryop_sha256[64];
    char address_sha256[64];
    int32_t module_uid;
    uint32_t address_count;
    uint32_t snapshot_count;
    uint32_t record_size_bytes;
    uint32_t completed_snapshots;
    uint32_t fatal_stage;
    uint32_t reserved0;
    uint32_t reserved1;
    struct MemoryControllerSnapshot snapshots[PSPRECOMP_MCSNAP_SNAPSHOT_COUNT];
    uint32_t tail_record_size_bytes;
    uint32_t end_magic;
};

_Static_assert(sizeof(struct MemoryControllerSnapshotEntry) == 8, "entry size");
_Static_assert(sizeof(struct MemoryControllerSnapshot) == 100, "snapshot size");
_Static_assert(sizeof(struct MemoryControllerSnapshotRecord) == PSPRECOMP_MCSNAP_RECORD_SIZE_BYTES, "record size");

extern int module_start(SceSize args, void *argp);
extern void psprecomp_memory_controller_snapshot_read(struct MemoryControllerSnapshot *snapshot, uint32_t snapshot_index);

static struct MemoryControllerSnapshotRecord record;
static const char output_path[] = "host0:/psprecomp_memory_controller_snapshot_v2.bin";

static void copy_hash(char *dst, const char *src, uint32_t capacity)
{
    uint32_t index;
    for (index = 0; index < capacity; ++index) {
        dst[index] = src[index];
    }
}

static void init_record(void)
{
    record.magic0 = PSPRECOMP_MCSNAP_MAGIC0;
    record.magic1 = PSPRECOMP_MCSNAP_MAGIC1;
    record.schema_version = 1u;
    record.payload_version = PSPRECOMP_MCSNAP_PAYLOAD_VERSION;
    copy_hash(record.source_bundle_sha256, PSPRECOMP_MCSNAP_SOURCE_SHA256, sizeof(record.source_bundle_sha256));
    copy_hash(record.trace_profile_sha256, PSPRECOMP_MCSNAP_PROFILE_SHA256, sizeof(record.trace_profile_sha256));
    copy_hash(record.research_doc_sha256, PSPRECOMP_MCSNAP_RESEARCH_SHA256, sizeof(record.research_doc_sha256));
    copy_hash(record.uofw_memoryop_sha256, PSPRECOMP_MCSNAP_MEMORYOP_SHA256, sizeof(record.uofw_memoryop_sha256));
    copy_hash(record.address_sha256, PSPRECOMP_MCSNAP_ADDRESS_SHA256, sizeof(record.address_sha256));
    record.module_uid = sceKernelGetModuleIdByAddress(&module_start);
    record.address_count = PSPRECOMP_MCSNAP_ADDRESS_COUNT;
    record.snapshot_count = PSPRECOMP_MCSNAP_SNAPSHOT_COUNT;
    record.record_size_bytes = PSPRECOMP_MCSNAP_RECORD_SIZE_BYTES;
    record.completed_snapshots = 0u;
    record.fatal_stage = PSPRECOMP_MCSNAP_FATAL_NONE;
    record.reserved0 = 0u;
    record.reserved1 = 0u;
    record.tail_record_size_bytes = PSPRECOMP_MCSNAP_RECORD_SIZE_BYTES;
    record.end_magic = PSPRECOMP_MCSNAP_END_MAGIC;
}

static void write_record(void)
{
    SceUID fd = sceIoOpen(output_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0666);
    if (fd < 0) {
        record.fatal_stage = PSPRECOMP_MCSNAP_FATAL_OPEN;
        return;
    }
    int written = sceIoWrite(fd, &record, sizeof(record));
    if (written != (int)sizeof(record)) {
        record.fatal_stage = PSPRECOMP_MCSNAP_FATAL_WRITE;
    }
    int closed = sceIoClose(fd);
    if (closed < 0 && record.fatal_stage == PSPRECOMP_MCSNAP_FATAL_NONE) {
        record.fatal_stage = PSPRECOMP_MCSNAP_FATAL_CLOSE;
    }
}

int module_start(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    init_record();
    psprecomp_memory_controller_snapshot_read(&record.snapshots[0], 0u);
    record.completed_snapshots = 1u;
    psprecomp_memory_controller_snapshot_read(&record.snapshots[1], 1u);
    record.completed_snapshots = 2u;
    write_record();
    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
