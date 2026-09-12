#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <stdint.h>
#include "build_id.h"

PSP_MODULE_INFO("psprecomp_kirk_cmd15", PSP_MODULE_KERNEL, 1, 0);
PSP_MAIN_THREAD_ATTR(0);

#define MAGIC0 0x4B505350u
#define MAGIC1 0x3135314Bu
#define END_MAGIC 0x3152444Bu
#define COMMAND 15
#define SERVICE_SIZE 0x1cu
#define LINE_SIZE 64u
#define BUFFER_SIZE (LINE_SIZE * 3u)
#define SERVICE_OFFSET LINE_SIZE
#define FATAL_NONE 0u
#define FATAL_OPEN 1u
#define FATAL_WRITE 2u
#define FATAL_CLOSE 3u
#define PHYS_MASK 0x1fffffffu

struct Record {
    uint32_t magic0, magic1, schema_version, payload_version;
    char source_sha256[64], profile_sha256[64], memlmd_sha256[64], kirk_rom_sha256[64];
    int32_t module_uid;
    uint32_t record_size_bytes, fatal_stage, issued_service_call;
    int32_t service_result;
    uint32_t input_cached_address, input_physical_address;
    uint32_t output_cached_address, output_physical_address;
    uint8_t input_before[BUFFER_SIZE], input_after[BUFFER_SIZE];
    uint8_t output_before[BUFFER_SIZE], output_after[BUFFER_SIZE];
    uint32_t tail_record_size_bytes, end_magic;
};
_Static_assert(sizeof(struct Record) == PSPRECOMP_K15_RECORD_SIZE, "record size");
extern int sceUtilsBufferCopyWithRange(void *outbuff, int outsize, void *inbuff, int insize, int cmd);
extern void sceKernelDcacheWritebackInvalidateRange(const void *p, unsigned int size);
extern void sceKernelDcacheInvalidateRange(const void *p, unsigned int size);
extern int module_start(SceSize args, void *argp);
extern int module_stop(SceSize args, void *argp);

static struct Record record;
static uint8_t input_buffer[BUFFER_SIZE] __attribute__((aligned(LINE_SIZE)));
static uint8_t output_buffer[BUFFER_SIZE] __attribute__((aligned(LINE_SIZE)));
static const char output_path[] = "host0:/psprecomp_kirk_cmd15_seed_v1.bin";

static void copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t size) { uint32_t i; for (i = 0; i < size; ++i) dst[i] = src[i]; }
static void copy_hash(char *dst, const char *src) { uint32_t i; for (i = 0; i < 64u; ++i) dst[i] = src[i]; }
static uint32_t physical(const void *ptr) { return ((uint32_t)(uintptr_t)ptr) & PHYS_MASK; }
static uint8_t *input(void) { return input_buffer + SERVICE_OFFSET; }
static uint8_t *output(void) { return output_buffer + SERVICE_OFFSET; }
static void fill(uint8_t *dst, uint8_t base) { uint32_t i; for (i = 0; i < BUFFER_SIZE; ++i) dst[i] = (uint8_t)(base + i); }

static void init_record(void) {
    record.magic0 = MAGIC0; record.magic1 = MAGIC1; record.schema_version = 1u;
    record.payload_version = PSPRECOMP_K15_PAYLOAD_VERSION;
    copy_hash(record.source_sha256, PSPRECOMP_K15_SOURCE_SHA256); copy_hash(record.profile_sha256, PSPRECOMP_K15_PROFILE_SHA256);
    copy_hash(record.memlmd_sha256, PSPRECOMP_K15_MEMLMD_SHA256); copy_hash(record.kirk_rom_sha256, PSPRECOMP_K15_KIRK_ROM_SHA256);
    record.module_uid = sceKernelGetModuleIdByAddress(&module_start);
    record.record_size_bytes = PSPRECOMP_K15_RECORD_SIZE; record.service_result = -1;
    record.input_cached_address = (uint32_t)(uintptr_t)input(); record.input_physical_address = physical(input());
    record.output_cached_address = (uint32_t)(uintptr_t)output(); record.output_physical_address = physical(output());
    record.tail_record_size_bytes = PSPRECOMP_K15_RECORD_SIZE; record.end_magic = END_MAGIC;
}
static int write_record(void) {
    int result;
    SceUID fd = sceIoOpen(output_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0666);
    if (fd < 0) { record.fatal_stage = FATAL_OPEN; return fd; }
    result = sceIoWrite(fd, &record, sizeof(record));
    if (result != (int)sizeof(record)) {
        record.fatal_stage = FATAL_WRITE;
        (void)sceIoClose(fd);
        return result < 0 ? result : -1;
    }
    result = sceIoClose(fd);
    if (result < 0) { record.fatal_stage = FATAL_CLOSE; return result; }
    return 0;
}
int module_start(SceSize args, void *argp) {
    static const uint8_t captured_input[SERVICE_SIZE] = PSPRECOMP_K15_INPUT_BYTES;
    (void)args; (void)argp; init_record(); fill(input_buffer, 0x31u); fill(output_buffer, 0xb1u);
    copy_bytes(input(), captured_input, SERVICE_SIZE);
    copy_bytes(record.input_before, input_buffer, BUFFER_SIZE); copy_bytes(record.output_before, output_buffer, BUFFER_SIZE);
    sceKernelDcacheWritebackInvalidateRange(input_buffer, BUFFER_SIZE); sceKernelDcacheWritebackInvalidateRange(output_buffer, BUFFER_SIZE);
    record.issued_service_call = 1u;
    record.service_result = sceUtilsBufferCopyWithRange(output(), SERVICE_SIZE, input(), SERVICE_SIZE, COMMAND);
    sceKernelDcacheInvalidateRange(input_buffer, BUFFER_SIZE); sceKernelDcacheInvalidateRange(output_buffer, BUFFER_SIZE);
    copy_bytes(record.input_after, input_buffer, BUFFER_SIZE); copy_bytes(record.output_after, output_buffer, BUFFER_SIZE);
    return write_record();
}
int module_stop(SceSize args, void *argp) { (void)args; (void)argp; return 0; }
