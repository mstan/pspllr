/*
 * KIRK command-17 destination probe.
 *
 * This package measures the official semaphore API boundary only.  It uses
 * the public synthetic 100-byte command-17 vector from the host ECDSA tests,
 * calls the API with either a literal NULL/zero destination or an owned
 * guarded destination, and records all eight exact API returns in one
 * exclusive host0 record.  It does not touch KIRK or memory-controller MMIO.
 */

#include <stdint.h>
#include <stddef.h>

#ifdef PSPRECOMP_K17_DEST_HOST_TEST
typedef unsigned int SceSize;
#define PSP_MODULE_KERNEL 0x1000
#define PSP_MODULE_SINGLE_LOAD 0x0002
#define PSP_MODULE_SINGLE_START 0x0004
#define PSP_O_WRONLY 0x0001
#define PSP_O_CREAT 0x0200
#define PSP_O_EXCL 0x0800
#define PSP_MODULE_INFO(name, attributes, major, minor)
#define PSP_MAIN_THREAD_ATTR(attributes)
#else
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#endif

#include "build_id.h"

#define K17_MAGIC0 0x4B505350u
#define K17_MAGIC1 0x3137314Bu
#define K17_END_MAGIC 0x3152444Bu
#define K17_VALID_NULL 0u
#define K17_VALID_OWNED 1u
#define K17_MISMATCH_NULL 2u
#define K17_MISMATCH_OWNED 3u
#define K17_LINE_SIZE 64u
#define K17_PHYS_MASK 0x1fffffffu
#define K17_FATAL_NONE 0u
#define K17_FATAL_OPEN 1u
#define K17_FATAL_WRITE 2u
#define K17_FATAL_CLOSE 3u
#define K17_GUARD_OFFSET PSPRECOMP_K17_SERVICE_OFFSET

PSP_MODULE_INFO("psprecomp_kirk_cmd17", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD |
                    PSP_MODULE_SINGLE_START, 1, 0);
PSP_MAIN_THREAD_ATTR(0);

extern int sceUtilsBufferCopyWithRange(void *outbuff, int outsize,
                                       void *inbuff, int insize, int cmd);
extern void sceKernelDcacheWritebackInvalidateRange(const void *p,
                                                     unsigned int size);
extern void sceKernelDcacheInvalidateRange(const void *p, unsigned int size);
extern int sceKernelGetModuleIdByAddress(const void *address);
extern int sceIoOpen(const char *file, int flags, int mode);
extern int sceIoWrite(int descriptor, const void *data, unsigned int size);
extern int sceIoClose(int descriptor);
extern int module_start(SceSize args, void *argp);
extern int module_stop(SceSize args, void *argp);

typedef struct K17Row {
    uint32_t repetition;
    uint32_t operation;
    uint32_t destination_mode;
    uint32_t input_size;
    uint32_t output_size;
    int32_t service_result;
    uint32_t input_cached_address;
    uint32_t input_physical_address;
    uint32_t output_guard_cached_address;
    uint32_t output_guard_physical_address;
    uint32_t destination_cached_address;
    uint32_t destination_physical_address;
    uint8_t input_before[PSPRECOMP_K17_BUFFER_SIZE];
    uint8_t input_after[PSPRECOMP_K17_BUFFER_SIZE];
    uint8_t output_before[PSPRECOMP_K17_BUFFER_SIZE];
    uint8_t output_after[PSPRECOMP_K17_BUFFER_SIZE];
} K17Row;

typedef struct K17Record {
    uint32_t magic0;
    uint32_t magic1;
    uint32_t schema_version;
    uint32_t payload_version;
    char source_sha256[64];
    char profile_sha256[64];
    char memlmd_sha256[64];
    char kirk_rom_sha256[64];
    int32_t module_uid;
    uint32_t record_size_bytes;
    uint32_t fatal_stage;
    uint32_t row_count;
    uint32_t issued_service_calls;
    K17Row rows[PSPRECOMP_K17_ROW_COUNT];
    uint32_t tail_record_size_bytes;
    uint32_t end_magic;
} K17Record;

_Static_assert(sizeof(K17Row) == PSPRECOMP_K17_ROW_SIZE,
               "command-17 row size");
_Static_assert(sizeof(K17Record) == PSPRECOMP_K17_RECORD_SIZE,
               "command-17 record size");

static K17Record record;
static int record_descriptor = -1;
static uint8_t input_buffer[PSPRECOMP_K17_BUFFER_SIZE]
    __attribute__((aligned(K17_LINE_SIZE)));
static uint8_t output_buffer[PSPRECOMP_K17_BUFFER_SIZE]
    __attribute__((aligned(K17_LINE_SIZE)));
static const char output_path[] =
    "host0:/psprecomp_kirk_cmd17_destination_v1.bin";

static void copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t size)
{
    uint32_t index;
    for (index = 0u; index < size; ++index) dst[index] = src[index];
}

static void copy_hash(char *dst, const char *src)
{
    uint32_t index;
    for (index = 0u; index < 64u; ++index) dst[index] = src[index];
}

static uint32_t physical(const void *ptr)
{
    return ((uint32_t)(uintptr_t)ptr) & K17_PHYS_MASK;
}

static uint8_t *input_payload(void)
{
    return input_buffer + K17_GUARD_OFFSET;
}

static uint8_t *output_payload(void)
{
    return output_buffer + K17_GUARD_OFFSET;
}

static void fill_buffer(uint8_t *buffer, uint8_t base)
{
    uint32_t index;
    for (index = 0u; index < PSPRECOMP_K17_BUFFER_SIZE; ++index) {
        buffer[index] = (uint8_t)(base + index);
    }
}

static void init_record(void)
{
    record.magic0 = K17_MAGIC0;
    record.magic1 = K17_MAGIC1;
    record.schema_version = 1u;
    record.payload_version = PSPRECOMP_K17_PAYLOAD_VERSION;
    copy_hash(record.source_sha256, PSPRECOMP_K17_SOURCE_SHA256);
    copy_hash(record.profile_sha256, PSPRECOMP_K17_PROFILE_SHA256);
    copy_hash(record.memlmd_sha256, PSPRECOMP_K17_MEMLMD_SHA256);
    copy_hash(record.kirk_rom_sha256, PSPRECOMP_K17_KIRK_ROM_SHA256);
    record.module_uid = sceKernelGetModuleIdByAddress(&module_start);
    record.record_size_bytes = PSPRECOMP_K17_RECORD_SIZE;
    record.fatal_stage = K17_FATAL_NONE;
    record.row_count = PSPRECOMP_K17_ROW_COUNT;
    record.issued_service_calls = 0u;
    record.tail_record_size_bytes = 0u;
    record.end_magic = 0u;
}

static void prepare_row(K17Row *row, uint32_t repetition,
                        uint32_t operation)
{
    const uint32_t mismatch = operation >= K17_MISMATCH_NULL;
    const uint32_t owned = (operation & 1u) != 0u;
    fill_buffer(input_buffer, (uint8_t)(0x21u + repetition * 0x20u + operation));
    fill_buffer(output_buffer, (uint8_t)(0xa1u + repetition * 0x20u + operation));
    {
        static const uint8_t canonical_input[PSPRECOMP_K17_INPUT_SIZE] =
            PSPRECOMP_K17_INPUT_BYTES;
        copy_bytes(input_payload(), canonical_input, PSPRECOMP_K17_INPUT_SIZE);
    }
    if (mismatch) input_payload()[0x28u] ^= 1u;

    row->repetition = repetition;
    row->operation = operation;
    row->destination_mode = owned;
    row->input_size = PSPRECOMP_K17_INPUT_SIZE;
    row->output_size = owned ? PSPRECOMP_K17_INPUT_SIZE : 0u;
    row->input_cached_address = (uint32_t)(uintptr_t)input_payload();
    row->input_physical_address = physical(input_payload());
    row->output_guard_cached_address = (uint32_t)(uintptr_t)output_buffer;
    row->output_guard_physical_address = physical(output_buffer);
    row->destination_cached_address = owned
        ? (uint32_t)(uintptr_t)output_payload() : 0u;
    row->destination_physical_address = owned ? physical(output_payload()) : 0u;
    copy_bytes(row->input_before, input_buffer, PSPRECOMP_K17_BUFFER_SIZE);
    copy_bytes(row->output_before, output_buffer, PSPRECOMP_K17_BUFFER_SIZE);

    sceKernelDcacheWritebackInvalidateRange(input_buffer,
                                            PSPRECOMP_K17_BUFFER_SIZE);
    sceKernelDcacheWritebackInvalidateRange(output_buffer,
                                            PSPRECOMP_K17_BUFFER_SIZE);
    ++record.issued_service_calls;
    if (owned) {
        row->service_result = sceUtilsBufferCopyWithRange(
            output_payload(), (int)PSPRECOMP_K17_INPUT_SIZE, input_payload(),
            (int)PSPRECOMP_K17_INPUT_SIZE, (int)PSPRECOMP_K17_COMMAND);
    } else {
        row->service_result = sceUtilsBufferCopyWithRange(
            (void *)0, 0, input_payload(), (int)PSPRECOMP_K17_INPUT_SIZE,
            (int)PSPRECOMP_K17_COMMAND);
    }
    sceKernelDcacheInvalidateRange(input_buffer, PSPRECOMP_K17_BUFFER_SIZE);
    sceKernelDcacheInvalidateRange(output_buffer, PSPRECOMP_K17_BUFFER_SIZE);
    copy_bytes(row->input_after, input_buffer, PSPRECOMP_K17_BUFFER_SIZE);
    copy_bytes(row->output_after, output_buffer, PSPRECOMP_K17_BUFFER_SIZE);
}

static int reserve_record_file(void)
{
    record_descriptor = sceIoOpen(output_path,
                                  PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL,
                                  0666);
    if (record_descriptor < 0) {
        record.fatal_stage = K17_FATAL_OPEN;
        return record_descriptor;
    }
    return 0;
}

static int finish_record_file(void)
{
    int result;
    record.tail_record_size_bytes = PSPRECOMP_K17_RECORD_SIZE;
    record.end_magic = K17_END_MAGIC;
    result = sceIoWrite(record_descriptor, &record, sizeof(record));
    if (result != (int)sizeof(record)) {
        record.fatal_stage = K17_FATAL_WRITE;
        (void)sceIoClose(record_descriptor);
        record_descriptor = -1;
        return result < 0 ? result : -1;
    }
    result = sceIoClose(record_descriptor);
    record_descriptor = -1;
    if (result < 0) {
        record.fatal_stage = K17_FATAL_CLOSE;
        return result;
    }
    return 0;
}

int module_start(SceSize args, void *argp)
{
    uint32_t repetition;
    uint32_t operation;
    (void)args;
    (void)argp;
    init_record();
    if (reserve_record_file() < 0) return -1;
    for (repetition = 0u; repetition < 2u; ++repetition) {
        for (operation = 0u; operation < 4u; ++operation) {
            prepare_row(&record.rows[repetition * 4u + operation],
                        repetition, operation);
        }
    }
    return finish_record_file();
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
