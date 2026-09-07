#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <stdint.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_kirk_memprot", PSP_MODULE_KERNEL, 1, 0);
PSP_MAIN_THREAD_ATTR(0);

#define PSPRECOMP_KMP_MAGIC0 0x4B505350u
#define PSPRECOMP_KMP_MAGIC1 0x31504D43u
#define PSPRECOMP_KMP_END_MAGIC 0x31504D4Bu
#define PSPRECOMP_KMP_COMMAND_SHA1 11
#define PSPRECOMP_KMP_PAYLOAD_SIZE 32u
#define PSPRECOMP_KMP_INPUT_SIZE (4u + PSPRECOMP_KMP_PAYLOAD_SIZE)
#define PSPRECOMP_KMP_SHA1_SIZE 20u
#define PSPRECOMP_KMP_LINE_SIZE 64u
#define PSPRECOMP_KMP_BUFFER_SIZE (PSPRECOMP_KMP_LINE_SIZE * 3u)
#define PSPRECOMP_KMP_SERVICE_OFFSET PSPRECOMP_KMP_LINE_SIZE
#define PSPRECOMP_KMP_REG_COUNT 7u
#define PSPRECOMP_KMP_FATAL_NONE 0u
#define PSPRECOMP_KMP_FATAL_BUFFER_RANGE 1u
#define PSPRECOMP_KMP_FATAL_PROTECTION_NIBBLE 2u
#define PSPRECOMP_KMP_FATAL_OPEN 10u
#define PSPRECOMP_KMP_FATAL_WRITE 11u
#define PSPRECOMP_KMP_FATAL_CLOSE 12u
#define PSPRECOMP_KMP_PHYS_MASK 0x1FFFFFFFu
#define PSPRECOMP_KMP_MAIN_RAM_BASE 0x08000000u
#define PSPRECOMP_KMP_PROTECTED_C_END 0x08400000u
#define PSPRECOMP_KMP_TABLE_LIMIT 0x08800000u

struct KirkMemProtEntry { uint32_t address; uint32_t value; };
struct KirkMemProtSnapshot { uint32_t snapshot_index; struct KirkMemProtEntry entries[PSPRECOMP_KMP_REG_COUNT]; };
struct KirkMemProtRecord {
    uint32_t magic0, magic1, schema_version, payload_version;
    char source_bundle_sha256[64], trace_profile_sha256[64], uofw_memoryop_sha256[64];
    char uofw_memlmd_sha256[64], uofw_kirk_rom_sha256[64], input_payload_sha256[64];
    int32_t module_uid;
    uint32_t record_size_bytes, completed_snapshots, fatal_stage, issued_service_call;
    int32_t service_result;
    uint32_t input_size, payload_size, input_cached_address, input_physical_address;
    uint32_t output_cached_address, output_physical_address;
    uint32_t input_protection_slot_index, input_protection_nibble;
    uint32_t output_protection_slot_index, output_protection_nibble;
    struct KirkMemProtSnapshot snapshots[2];
    uint8_t expected_sha1[PSPRECOMP_KMP_SHA1_SIZE];
    uint8_t output_before[PSPRECOMP_KMP_SHA1_SIZE];
    uint8_t output_after[PSPRECOMP_KMP_SHA1_SIZE];
    uint8_t input_middle_before[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t input_middle_after[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t output_middle_before[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t output_middle_after[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t input_prefix_guard_before[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t input_prefix_guard_after[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t input_suffix_guard_before[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t input_suffix_guard_after[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t output_prefix_guard_before[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t output_prefix_guard_after[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t output_suffix_guard_before[PSPRECOMP_KMP_LINE_SIZE];
    uint8_t output_suffix_guard_after[PSPRECOMP_KMP_LINE_SIZE];
    uint32_t tail_record_size_bytes, end_magic;
};

_Static_assert(sizeof(struct KirkMemProtEntry) == 8, "entry size");
_Static_assert(sizeof(struct KirkMemProtSnapshot) == 60, "snapshot size");
_Static_assert(sizeof(struct KirkMemProtRecord) == PSPRECOMP_KMP_RECORD_SIZE_BYTES, "record size");

extern int sceUtilsBufferCopyWithRange(void *outbuff, int outsize, void *inbuff, int insize, int cmd);
extern void sceKernelDcacheWritebackInvalidateRange(const void *p, unsigned int size);
extern void sceKernelDcacheInvalidateRange(const void *p, unsigned int size);
extern int module_start(SceSize args, void *argp);

static struct KirkMemProtRecord record;
static uint8_t kirk_input_buffer[PSPRECOMP_KMP_BUFFER_SIZE] __attribute__((aligned(64)));
static uint8_t kirk_output_buffer[PSPRECOMP_KMP_BUFFER_SIZE] __attribute__((aligned(64)));
static const char output_path[] = "host0:/psprecomp_kirk_memory_protection_v1.bin";
static const uint8_t expected_payload_sha1[PSPRECOMP_KMP_SHA1_SIZE] = {
    0x31u, 0xf7u, 0xf4u, 0xa8u, 0x5eu, 0x75u, 0x91u, 0x4au, 0xf6u, 0x3bu,
    0x60u, 0x17u, 0x90u, 0x6du, 0xbcu, 0x67u, 0x4fu, 0x03u, 0x9du, 0xb6u,
};
static const uint32_t mmio_addresses[PSPRECOMP_KMP_REG_COUNT] = {
    0xBC100040u, 0xBC000000u, 0xBC000004u, 0xBC000008u, 0xBC00000Cu, 0xBC000044u, 0xBC000048u,
};

static void copy_hash(char *dst, const char *src, uint32_t capacity) { uint32_t i; for (i = 0; i < capacity; ++i) dst[i] = src[i]; }
static void copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t size) { uint32_t i; for (i = 0; i < size; ++i) dst[i] = src[i]; }
static uint32_t physical_address(const void *ptr) { return ((uint32_t)(uintptr_t)ptr) & PSPRECOMP_KMP_PHYS_MASK; }
static uint8_t *service_input(void) { return kirk_input_buffer + PSPRECOMP_KMP_SERVICE_OFFSET; }
static uint8_t *service_output(void) { return kirk_output_buffer + PSPRECOMP_KMP_SERVICE_OFFSET; }

static void snapshot_regs(struct KirkMemProtSnapshot *snapshot, uint32_t snapshot_index)
{
    uint32_t i;
    snapshot->snapshot_index = snapshot_index;
    for (i = 0; i < PSPRECOMP_KMP_REG_COUNT; ++i) {
        volatile uint32_t *address = (volatile uint32_t *)(uintptr_t)mmio_addresses[i];
        snapshot->entries[i].address = mmio_addresses[i];
        snapshot->entries[i].value = *address;
    }
}

static uint32_t protection_nibble_for_physical(uint32_t physical, const struct KirkMemProtSnapshot *snapshot, uint32_t *slot_index)
{
    uint32_t slot, word_index, shift;
    if (physical < PSPRECOMP_KMP_MAIN_RAM_BASE || physical >= PSPRECOMP_KMP_TABLE_LIMIT) {
        *slot_index = 0xFFFFFFFFu;
        return 0xFFFFFFFFu;
    }
    slot = (physical - PSPRECOMP_KMP_MAIN_RAM_BASE) >> 18;
    word_index = slot >> 3;
    shift = (slot & 7u) * 4u;
    *slot_index = slot;
    return (snapshot->entries[1u + word_index].value >> shift) & 0xFu;
}

static void fill_line(uint8_t *line, uint8_t base)
{
    uint32_t i;
    for (i = 0; i < PSPRECOMP_KMP_LINE_SIZE; ++i) line[i] = (uint8_t)(base + i);
}

static void fill_input(void)
{
    uint32_t i;
    uint8_t *in = service_input();
    uint8_t *out = service_output();
    fill_line(kirk_input_buffer, 0x31u);
    fill_line(kirk_input_buffer + 2u * PSPRECOMP_KMP_LINE_SIZE, 0x71u);
    fill_line(kirk_output_buffer, 0xB1u);
    fill_line(kirk_output_buffer + 2u * PSPRECOMP_KMP_LINE_SIZE, 0xD1u);
    for (i = 0; i < PSPRECOMP_KMP_LINE_SIZE; ++i) {
        in[i] = 0x5Au;
        out[i] = 0xA5u;
    }
    in[0] = (uint8_t)PSPRECOMP_KMP_PAYLOAD_SIZE; in[1] = 0u; in[2] = 0u; in[3] = 0u;
    for (i = 0; i < PSPRECOMP_KMP_PAYLOAD_SIZE; ++i) in[4u + i] = (uint8_t)((i * 17u + 3u) & 0xFFu);
}

static void init_record(void)
{
    record.magic0 = PSPRECOMP_KMP_MAGIC0; record.magic1 = PSPRECOMP_KMP_MAGIC1;
    record.schema_version = 1u; record.payload_version = PSPRECOMP_KMP_PAYLOAD_VERSION;
    copy_hash(record.source_bundle_sha256, PSPRECOMP_KMP_SOURCE_SHA256, sizeof(record.source_bundle_sha256));
    copy_hash(record.trace_profile_sha256, PSPRECOMP_KMP_PROFILE_SHA256, sizeof(record.trace_profile_sha256));
    copy_hash(record.uofw_memoryop_sha256, PSPRECOMP_KMP_MEMORYOP_SHA256, sizeof(record.uofw_memoryop_sha256));
    copy_hash(record.uofw_memlmd_sha256, PSPRECOMP_KMP_MEMLMD_SHA256, sizeof(record.uofw_memlmd_sha256));
    copy_hash(record.uofw_kirk_rom_sha256, PSPRECOMP_KMP_KIRK_ROM_SHA256, sizeof(record.uofw_kirk_rom_sha256));
    copy_hash(record.input_payload_sha256, PSPRECOMP_KMP_PAYLOAD_SHA256, sizeof(record.input_payload_sha256));
    record.module_uid = sceKernelGetModuleIdByAddress(&module_start);
    record.record_size_bytes = PSPRECOMP_KMP_RECORD_SIZE_BYTES; record.completed_snapshots = 0u;
    record.fatal_stage = PSPRECOMP_KMP_FATAL_NONE; record.issued_service_call = 0u; record.service_result = -1;
    record.input_size = PSPRECOMP_KMP_INPUT_SIZE; record.payload_size = PSPRECOMP_KMP_PAYLOAD_SIZE;
    record.input_cached_address = (uint32_t)(uintptr_t)service_input(); record.input_physical_address = physical_address(service_input());
    record.output_cached_address = (uint32_t)(uintptr_t)service_output(); record.output_physical_address = physical_address(service_output());
    record.input_protection_slot_index = 0xFFFFFFFFu; record.input_protection_nibble = 0xFFFFFFFFu;
    record.output_protection_slot_index = 0xFFFFFFFFu; record.output_protection_nibble = 0xFFFFFFFFu;
    copy_bytes(record.expected_sha1, expected_payload_sha1, PSPRECOMP_KMP_SHA1_SIZE);
    record.tail_record_size_bytes = PSPRECOMP_KMP_RECORD_SIZE_BYTES; record.end_magic = PSPRECOMP_KMP_END_MAGIC;
}

static void write_record(void)
{
    SceUID fd = sceIoOpen(output_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0666);
    if (fd < 0) { record.fatal_stage = PSPRECOMP_KMP_FATAL_OPEN; return; }
    int written = sceIoWrite(fd, &record, sizeof(record));
    if (written != (int)sizeof(record)) record.fatal_stage = PSPRECOMP_KMP_FATAL_WRITE;
    int closed = sceIoClose(fd);
    if (closed < 0 && record.fatal_stage == PSPRECOMP_KMP_FATAL_NONE) record.fatal_stage = PSPRECOMP_KMP_FATAL_CLOSE;
}

static int span_inside_c(uint32_t physical, uint32_t size)
{
    return physical >= PSPRECOMP_KMP_MAIN_RAM_BASE && physical + size >= physical && physical + size <= PSPRECOMP_KMP_PROTECTED_C_END;
}

int module_start(SceSize args, void *argp)
{
    (void)args; (void)argp;
    init_record(); fill_input();
    copy_bytes(record.output_before, service_output(), PSPRECOMP_KMP_SHA1_SIZE);
    copy_bytes(record.input_middle_before, service_input(), PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.output_middle_before, service_output(), PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.input_prefix_guard_before, kirk_input_buffer, PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.input_suffix_guard_before, kirk_input_buffer + 2u * PSPRECOMP_KMP_LINE_SIZE, PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.output_prefix_guard_before, kirk_output_buffer, PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.output_suffix_guard_before, kirk_output_buffer + 2u * PSPRECOMP_KMP_LINE_SIZE, PSPRECOMP_KMP_LINE_SIZE);
    snapshot_regs(&record.snapshots[0], 0u); record.completed_snapshots = 1u;
    record.input_protection_nibble = protection_nibble_for_physical(record.input_physical_address, &record.snapshots[0], &record.input_protection_slot_index);
    record.output_protection_nibble = protection_nibble_for_physical(record.output_physical_address, &record.snapshots[0], &record.output_protection_slot_index);
    if (!span_inside_c(record.input_physical_address, PSPRECOMP_KMP_INPUT_SIZE) || !span_inside_c(record.output_physical_address, PSPRECOMP_KMP_SHA1_SIZE)) {
        record.fatal_stage = PSPRECOMP_KMP_FATAL_BUFFER_RANGE;
    } else if (record.input_protection_nibble != 0xCu || record.output_protection_nibble != 0xCu) {
        record.fatal_stage = PSPRECOMP_KMP_FATAL_PROTECTION_NIBBLE;
    } else {
        sceKernelDcacheWritebackInvalidateRange(kirk_input_buffer, PSPRECOMP_KMP_BUFFER_SIZE);
        sceKernelDcacheWritebackInvalidateRange(kirk_output_buffer, PSPRECOMP_KMP_BUFFER_SIZE);
        record.issued_service_call = 1u;
        record.service_result = sceUtilsBufferCopyWithRange(service_output(), PSPRECOMP_KMP_SHA1_SIZE, service_input(), PSPRECOMP_KMP_INPUT_SIZE, PSPRECOMP_KMP_COMMAND_SHA1);
        sceKernelDcacheInvalidateRange(kirk_input_buffer, PSPRECOMP_KMP_BUFFER_SIZE);
        sceKernelDcacheInvalidateRange(kirk_output_buffer, PSPRECOMP_KMP_BUFFER_SIZE);
    }
    copy_bytes(record.output_after, service_output(), PSPRECOMP_KMP_SHA1_SIZE);
    copy_bytes(record.input_middle_after, service_input(), PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.output_middle_after, service_output(), PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.input_prefix_guard_after, kirk_input_buffer, PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.input_suffix_guard_after, kirk_input_buffer + 2u * PSPRECOMP_KMP_LINE_SIZE, PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.output_prefix_guard_after, kirk_output_buffer, PSPRECOMP_KMP_LINE_SIZE);
    copy_bytes(record.output_suffix_guard_after, kirk_output_buffer + 2u * PSPRECOMP_KMP_LINE_SIZE, PSPRECOMP_KMP_LINE_SIZE);
    snapshot_regs(&record.snapshots[1], 1u); record.completed_snapshots = 2u;
    write_record(); return 0;
}

int module_stop(SceSize args, void *argp) { (void)args; (void)argp; return 0; }
