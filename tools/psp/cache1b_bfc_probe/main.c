/*
 * CACHE1B BFC probe: kernel module wrapper around the measured leaf.
 *
 * The module owns a 64 KiB Main RAM buffer, derives a 32 KiB aligned P from
 * it, and hands the leaf two owned lines A = P + 0x0A00 and B = P + 0x2A00
 * that share D-cache set 0x28 with the target line 0xBFC00A00.  It never
 * touches a BFC address itself.
 *
 * The leaf writes its row through the K1 (uncached) alias, so the C module
 * must not hold cached copies of the record.  module_start therefore issues a
 * single targeted writeback-invalidate over the record's own range (owned
 * Main RAM, not a global flush and never a BFC address) and then accesses the
 * record exclusively through its own K1 alias.
 */

#include <stdint.h>
#include <stddef.h>

#ifdef PSPRECOMP_CACHE1B_BFC_HOST_TEST
typedef unsigned int SceSize;
#define PSP_MODULE_KERNEL 0x1000
#define PSP_MODULE_SINGLE_LOAD 0x0002
#define PSP_MODULE_SINGLE_START 0x0004
#define PSP_O_WRONLY 0x0001
#define PSP_O_CREAT 0x0200
#define PSP_O_EXCL 0x0800
#define PSP_MODULE_INFO(name, attributes, major, minor)
#else
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#endif

#include "build_id.h"
#include "cache1b_bfc_layout.h"

#ifdef PSPRECOMP_CACHE1B_BFC_HOST_TEST
/* The host build has no MIPS segment map.  The reported address of an object
 * is supplied by the test so that the alignment and bounds guards stay
 * reachable, while the pointer used for real accesses stays the host one. */
extern uint32_t psprecomp_cache1b_bfc_host_address_of(const volatile void *object);
extern volatile void *psprecomp_cache1b_bfc_host_uncached_ptr(volatile void *object);
/* Fault-injection seams.  The host implementations perform the production
 * computation unless a test deliberately perturbs them, so the alignment and
 * bounds guards below stay reachable without weakening the PSP build. */
extern uint32_t psprecomp_cache1b_bfc_host_buffer_bytes(void);
extern uint32_t psprecomp_cache1b_bfc_host_align_p(uint32_t base);
#define C1B_ADDRESS_OF(object) psprecomp_cache1b_bfc_host_address_of(object)
#define C1B_UNCACHED_PTR(object) psprecomp_cache1b_bfc_host_uncached_ptr(object)
#define C1B_BUFFER_USABLE_BYTES psprecomp_cache1b_bfc_host_buffer_bytes()
#define C1B_ALIGN_P(base) psprecomp_cache1b_bfc_host_align_p(base)
#else
#define C1B_ADDRESS_OF(object) ((uint32_t)(uintptr_t)(object))
#define C1B_UNCACHED_PTR(object) \
    ((volatile void *)(((uintptr_t)(object)) | (uintptr_t)C1B_UNCACHED_BIT))
#define C1B_BUFFER_USABLE_BYTES ((uint32_t)C1B_BUFFER_BYTES)
#define C1B_ALIGN_P(base) \
    ((((base) + (uint32_t)C1B_P_ALIGN - 1u)) & ~((uint32_t)C1B_P_ALIGN - 1u))
#endif

extern int sceIoOpen(const char *file, int flags, int mode);
extern int sceIoWrite(int descriptor, const void *data, unsigned int size);
extern int sceIoClose(int descriptor);
extern int sceKernelGetModuleIdByAddress(const void *address);
extern void sceKernelDcacheWritebackInvalidateRange(const void *address, unsigned int size);

extern void psprecomp_cache1b_bfc_leaf(volatile void *row_uncached);
extern const unsigned char psprecomp_cache1b_bfc_leaf_start[];
extern const unsigned char psprecomp_cache1b_bfc_leaf_end[];

PSP_MODULE_INFO("pspc1bbfcmiss", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START, 3, 0);

#define C1B_OUTPUT_PATH "host0:/psprecomp_cache1b_bfc_miss_v3.bin"
#define C1B_MODULE_STOP_REFUSE ((int)-1)
#define C1B_RESULT_UNATTEMPTED ((int32_t)0x80000000)

typedef struct Cache1bBfcRow {
    uint32_t a_cached;
    uint32_t b_cached;
    uint32_t a_uncached;
    uint32_t b_uncached;
    uint32_t row_index;
    uint32_t set_index_bits;
    uint32_t target_line;
    uint32_t target_a0;

    uint32_t entry_latch;
    uint32_t disabled_latch;
    uint32_t restored_latch;
    uint32_t saved_taglo;
    uint32_t saved_taghi;
    uint32_t restored_taglo;
    uint32_t restored_taghi;
    uint32_t config;
    uint32_t status_entry;
    uint32_t cause_entry;

    uint32_t initial_tag_way0;
    uint32_t initial_tag_way1;
    uint32_t initial_line_way0;
    uint32_t initial_line_way1;
    uint32_t initial_state_way0;
    uint32_t initial_state_way1;

    uint32_t pre_tag_way0;
    uint32_t pre_tag_way1;
    uint32_t pre_line_way0;
    uint32_t pre_line_way1;
    uint32_t pre_state_way0;
    uint32_t pre_state_way1;
    uint32_t pre_order;

    uint32_t pre_target_status;
    uint32_t pre_target_cause;
    uint32_t pre_target_latch;
    uint32_t post_target_status;
    uint32_t post_target_cause;
    uint32_t post_target_latch;
    uint32_t post_target_cp0_taglo;
    uint32_t post_target_cp0_taghi;

    uint32_t post_tag_way0;
    uint32_t post_tag_way1;
    uint32_t post_line_way0;
    uint32_t post_line_way1;
    uint32_t post_state_way0;
    uint32_t post_state_way1;
    uint32_t post_same_as_pre;

    uint32_t final_tag_way0;
    uint32_t final_tag_way1;
    uint32_t final_line_way0;
    uint32_t final_line_way1;
    uint32_t final_state_way0;
    uint32_t final_state_way1;

    uint32_t stage_flags;
    uint32_t observation_flags;
    uint32_t fatal_stage;
    uint32_t a0_after_target;

    uint32_t host_restore_ok;
    uint32_t host_leaf_called;
    uint32_t host_reserved0;
    uint32_t host_reserved1;

    uint32_t seed_a[C1B_LINE_WORDS];
    uint32_t seed_b[C1B_LINE_WORDS];
    uint32_t dirty_a[C1B_LINE_WORDS];
    uint32_t dirty_b[C1B_LINE_WORDS];
    uint32_t before_a[C1B_LINE_WORDS];
    uint32_t before_b[C1B_LINE_WORDS];
    uint32_t after_a[C1B_LINE_WORDS];
    uint32_t after_b[C1B_LINE_WORDS];
    uint32_t cached_final_a[C1B_LINE_WORDS];
    uint32_t cached_final_b[C1B_LINE_WORDS];
    uint32_t cleanup_a[C1B_LINE_WORDS];
    uint32_t cleanup_b[C1B_LINE_WORDS];
} Cache1bBfcRow;

typedef struct Cache1bBfcRecord {
    unsigned char magic[C1B_REC_MAGIC_BYTES];
    uint32_t schema_version;
    uint32_t payload_version;
    unsigned char source_bundle_sha256[C1B_REC_DIGEST_BYTES];
    unsigned char sequence_words_sha256[C1B_REC_DIGEST_BYTES];
    unsigned char trace_profile_sha256[C1B_REC_DIGEST_BYTES];

    int32_t module_uid;
    uint32_t record_address;
    uint32_t buffer_base;
    uint32_t buffer_size;
    uint32_t buffer_p;
    uint32_t buffer_end;
    uint32_t a_cached;
    uint32_t b_cached;
    uint32_t a_uncached;
    uint32_t b_uncached;
    uint32_t target_line;
    uint32_t target_a0;
    uint32_t target_word;
    uint32_t set_index_bits;
    uint32_t way_delta;
    uint32_t line_bytes;
    uint32_t expected_config;
    uint32_t leaf_start;
    uint32_t leaf_end;
    uint32_t row_count;
    uint32_t row_size;
    uint32_t completed_rows;
    uint32_t fatal_stage;
    uint32_t fatal_row;
    uint32_t restore_failed;
    uint32_t host_io_skipped;
    uint32_t output_open_attempted;
    int32_t output_open_result;
    uint32_t unload_permitted;
    uint32_t reserved[C1B_REC_RESERVED_WORDS];

    Cache1bBfcRow rows[C1B_ROW_COUNT];

    uint32_t structural_checksum;
    uint32_t record_size;
    uint32_t end_magic;
} Cache1bBfcRecord;

/* Every offset the assembly leaf uses is asserted against the shared header. */
#define C1B_ASSERT_ROW(field, macro) \
    _Static_assert(offsetof(Cache1bBfcRow, field) == (macro), \
                   "row offset " #field " disagrees with " #macro)
#define C1B_ASSERT_REC(field, macro) \
    _Static_assert(offsetof(Cache1bBfcRecord, field) == (macro), \
                   "record offset " #field " disagrees with " #macro)

C1B_ASSERT_ROW(a_cached, C1B_ROW_A_CACHED);
C1B_ASSERT_ROW(b_cached, C1B_ROW_B_CACHED);
C1B_ASSERT_ROW(a_uncached, C1B_ROW_A_UNCACHED);
C1B_ASSERT_ROW(b_uncached, C1B_ROW_B_UNCACHED);
C1B_ASSERT_ROW(row_index, C1B_ROW_ROW_INDEX);
C1B_ASSERT_ROW(set_index_bits, C1B_ROW_SET_INDEX_BITS);
C1B_ASSERT_ROW(target_line, C1B_ROW_TARGET_LINE);
C1B_ASSERT_ROW(target_a0, C1B_ROW_TARGET_A0);
C1B_ASSERT_ROW(entry_latch, C1B_ROW_ENTRY_LATCH);
C1B_ASSERT_ROW(disabled_latch, C1B_ROW_DISABLED_LATCH);
C1B_ASSERT_ROW(restored_latch, C1B_ROW_RESTORED_LATCH);
C1B_ASSERT_ROW(saved_taglo, C1B_ROW_SAVED_TAGLO);
C1B_ASSERT_ROW(saved_taghi, C1B_ROW_SAVED_TAGHI);
C1B_ASSERT_ROW(restored_taglo, C1B_ROW_RESTORED_TAGLO);
C1B_ASSERT_ROW(restored_taghi, C1B_ROW_RESTORED_TAGHI);
C1B_ASSERT_ROW(config, C1B_ROW_CONFIG);
C1B_ASSERT_ROW(status_entry, C1B_ROW_STATUS_ENTRY);
C1B_ASSERT_ROW(cause_entry, C1B_ROW_CAUSE_ENTRY);
C1B_ASSERT_ROW(initial_tag_way0, C1B_ROW_INITIAL_TAG_WAY0);
C1B_ASSERT_ROW(initial_tag_way1, C1B_ROW_INITIAL_TAG_WAY1);
C1B_ASSERT_ROW(initial_line_way0, C1B_ROW_INITIAL_LINE_WAY0);
C1B_ASSERT_ROW(initial_line_way1, C1B_ROW_INITIAL_LINE_WAY1);
C1B_ASSERT_ROW(initial_state_way0, C1B_ROW_INITIAL_STATE_WAY0);
C1B_ASSERT_ROW(initial_state_way1, C1B_ROW_INITIAL_STATE_WAY1);
C1B_ASSERT_ROW(pre_tag_way0, C1B_ROW_PRE_TAG_WAY0);
C1B_ASSERT_ROW(pre_tag_way1, C1B_ROW_PRE_TAG_WAY1);
C1B_ASSERT_ROW(pre_line_way0, C1B_ROW_PRE_LINE_WAY0);
C1B_ASSERT_ROW(pre_line_way1, C1B_ROW_PRE_LINE_WAY1);
C1B_ASSERT_ROW(pre_state_way0, C1B_ROW_PRE_STATE_WAY0);
C1B_ASSERT_ROW(pre_state_way1, C1B_ROW_PRE_STATE_WAY1);
C1B_ASSERT_ROW(pre_order, C1B_ROW_PRE_ORDER);
C1B_ASSERT_ROW(pre_target_status, C1B_ROW_PRE_TARGET_STATUS);
C1B_ASSERT_ROW(pre_target_cause, C1B_ROW_PRE_TARGET_CAUSE);
C1B_ASSERT_ROW(pre_target_latch, C1B_ROW_PRE_TARGET_LATCH);
C1B_ASSERT_ROW(post_target_status, C1B_ROW_POST_TARGET_STATUS);
C1B_ASSERT_ROW(post_target_cause, C1B_ROW_POST_TARGET_CAUSE);
C1B_ASSERT_ROW(post_target_latch, C1B_ROW_POST_TARGET_LATCH);
C1B_ASSERT_ROW(post_target_cp0_taglo, C1B_ROW_POST_TARGET_CP0_TAGLO);
C1B_ASSERT_ROW(post_target_cp0_taghi, C1B_ROW_POST_TARGET_CP0_TAGHI);
C1B_ASSERT_ROW(post_tag_way0, C1B_ROW_POST_TAG_WAY0);
C1B_ASSERT_ROW(post_tag_way1, C1B_ROW_POST_TAG_WAY1);
C1B_ASSERT_ROW(post_line_way0, C1B_ROW_POST_LINE_WAY0);
C1B_ASSERT_ROW(post_line_way1, C1B_ROW_POST_LINE_WAY1);
C1B_ASSERT_ROW(post_state_way0, C1B_ROW_POST_STATE_WAY0);
C1B_ASSERT_ROW(post_state_way1, C1B_ROW_POST_STATE_WAY1);
C1B_ASSERT_ROW(post_same_as_pre, C1B_ROW_POST_SAME_AS_PRE);
C1B_ASSERT_ROW(final_tag_way0, C1B_ROW_FINAL_TAG_WAY0);
C1B_ASSERT_ROW(final_tag_way1, C1B_ROW_FINAL_TAG_WAY1);
C1B_ASSERT_ROW(final_line_way0, C1B_ROW_FINAL_LINE_WAY0);
C1B_ASSERT_ROW(final_line_way1, C1B_ROW_FINAL_LINE_WAY1);
C1B_ASSERT_ROW(final_state_way0, C1B_ROW_FINAL_STATE_WAY0);
C1B_ASSERT_ROW(final_state_way1, C1B_ROW_FINAL_STATE_WAY1);
C1B_ASSERT_ROW(stage_flags, C1B_ROW_STAGE_FLAGS);
C1B_ASSERT_ROW(observation_flags, C1B_ROW_OBSERVATION_FLAGS);
C1B_ASSERT_ROW(fatal_stage, C1B_ROW_FATAL_STAGE);
C1B_ASSERT_ROW(a0_after_target, C1B_ROW_A0_AFTER_TARGET);
C1B_ASSERT_ROW(host_restore_ok, C1B_ROW_HOST_RESTORE_OK);
C1B_ASSERT_ROW(host_leaf_called, C1B_ROW_HOST_LEAF_CALLED);
C1B_ASSERT_ROW(host_reserved0, C1B_ROW_HOST_RESERVED0);
C1B_ASSERT_ROW(host_reserved1, C1B_ROW_HOST_RESERVED1);
C1B_ASSERT_ROW(seed_a, C1B_ROW_SEED_A);
C1B_ASSERT_ROW(seed_b, C1B_ROW_SEED_B);
C1B_ASSERT_ROW(dirty_a, C1B_ROW_DIRTY_A);
C1B_ASSERT_ROW(dirty_b, C1B_ROW_DIRTY_B);
C1B_ASSERT_ROW(before_a, C1B_ROW_BEFORE_A);
C1B_ASSERT_ROW(before_b, C1B_ROW_BEFORE_B);
C1B_ASSERT_ROW(after_a, C1B_ROW_AFTER_A);
C1B_ASSERT_ROW(after_b, C1B_ROW_AFTER_B);
C1B_ASSERT_ROW(cached_final_a, C1B_ROW_CACHED_FINAL_A);
C1B_ASSERT_ROW(cached_final_b, C1B_ROW_CACHED_FINAL_B);
C1B_ASSERT_ROW(cleanup_a, C1B_ROW_CLEANUP_A);
C1B_ASSERT_ROW(cleanup_b, C1B_ROW_CLEANUP_B);
_Static_assert(sizeof(Cache1bBfcRow) == C1B_ROW_SIZE, "row size disagrees with C1B_ROW_SIZE");

C1B_ASSERT_REC(magic, C1B_REC_MAGIC);
C1B_ASSERT_REC(schema_version, C1B_REC_SCHEMA_VERSION);
C1B_ASSERT_REC(payload_version, C1B_REC_PAYLOAD_VERSION);
C1B_ASSERT_REC(source_bundle_sha256, C1B_REC_SOURCE_BUNDLE_SHA256);
C1B_ASSERT_REC(sequence_words_sha256, C1B_REC_SEQUENCE_WORDS_SHA256);
C1B_ASSERT_REC(trace_profile_sha256, C1B_REC_TRACE_PROFILE_SHA256);
C1B_ASSERT_REC(module_uid, C1B_REC_MODULE_UID);
C1B_ASSERT_REC(record_address, C1B_REC_RECORD_ADDRESS);
C1B_ASSERT_REC(buffer_base, C1B_REC_BUFFER_BASE);
C1B_ASSERT_REC(buffer_size, C1B_REC_BUFFER_SIZE);
C1B_ASSERT_REC(buffer_p, C1B_REC_BUFFER_P);
C1B_ASSERT_REC(buffer_end, C1B_REC_BUFFER_END);
C1B_ASSERT_REC(a_cached, C1B_REC_A_CACHED);
C1B_ASSERT_REC(b_cached, C1B_REC_B_CACHED);
C1B_ASSERT_REC(a_uncached, C1B_REC_A_UNCACHED);
C1B_ASSERT_REC(b_uncached, C1B_REC_B_UNCACHED);
C1B_ASSERT_REC(target_line, C1B_REC_TARGET_LINE);
C1B_ASSERT_REC(target_a0, C1B_REC_TARGET_A0);
C1B_ASSERT_REC(target_word, C1B_REC_TARGET_WORD);
C1B_ASSERT_REC(set_index_bits, C1B_REC_SET_INDEX_BITS);
C1B_ASSERT_REC(way_delta, C1B_REC_WAY_DELTA);
C1B_ASSERT_REC(line_bytes, C1B_REC_LINE_BYTES);
C1B_ASSERT_REC(expected_config, C1B_REC_EXPECTED_CONFIG);
C1B_ASSERT_REC(leaf_start, C1B_REC_LEAF_START);
C1B_ASSERT_REC(leaf_end, C1B_REC_LEAF_END);
C1B_ASSERT_REC(row_count, C1B_REC_ROW_COUNT);
C1B_ASSERT_REC(row_size, C1B_REC_ROW_SIZE);
C1B_ASSERT_REC(completed_rows, C1B_REC_COMPLETED_ROWS);
C1B_ASSERT_REC(fatal_stage, C1B_REC_FATAL_STAGE);
C1B_ASSERT_REC(fatal_row, C1B_REC_FATAL_ROW);
C1B_ASSERT_REC(restore_failed, C1B_REC_RESTORE_FAILED);
C1B_ASSERT_REC(host_io_skipped, C1B_REC_HOST_IO_SKIPPED);
C1B_ASSERT_REC(output_open_attempted, C1B_REC_OUTPUT_OPEN_ATTEMPTED);
C1B_ASSERT_REC(output_open_result, C1B_REC_OUTPUT_OPEN_RESULT);
C1B_ASSERT_REC(unload_permitted, C1B_REC_UNLOAD_PERMITTED);
C1B_ASSERT_REC(reserved, C1B_REC_RESERVED);
C1B_ASSERT_REC(rows, C1B_REC_ROWS);
C1B_ASSERT_REC(structural_checksum, C1B_REC_STRUCTURAL_CHECKSUM);
C1B_ASSERT_REC(record_size, C1B_REC_RECORD_SIZE);
C1B_ASSERT_REC(end_magic, C1B_REC_END_MAGIC);
_Static_assert(sizeof(Cache1bBfcRecord) == C1B_REC_SIZE, "record size disagrees with C1B_REC_SIZE");
_Static_assert((C1B_REC_SIZE % C1B_LINE_BYTES) == 0, "record must be a whole number of cache lines");

int module_start(SceSize args, void *argp);
int module_stop(SceSize args, void *argp);

static volatile Cache1bBfcRecord record __attribute__((aligned(C1B_LINE_BYTES)));
static unsigned char owned_buffer[C1B_BUFFER_BYTES] __attribute__((aligned(C1B_LINE_BYTES)));
static volatile Cache1bBfcRecord *rec;

static volatile uint32_t lifetime_restore_failed;
static volatile uint32_t lifetime_host_io_skipped;
static volatile uint32_t lifetime_output_failed;
static volatile int32_t lifetime_output_result;
static volatile uint32_t lifetime_unload_permitted;

/*
 * Unload policy.  Unload is refused ONLY when the machine state is unsafe:
 * an unverified restore of the interrupt latch or the CP0 tag registers, or
 * the record-alignment refusal that leaves the record's cache coherency
 * unresolved.  A host0 open/write/close failure with a verified-restored
 * machine is safe to unload - stranding the module would force a device
 * reset for no safety benefit.  Such a failure stays observable in
 * output_open_result inside the record, in lifetime_output_failed and in
 * lifetime_output_result, and the record itself remains in RAM for as long
 * as the module is loaded.
 */
static void update_unload_permission(void)
{
    lifetime_unload_permitted =
        (lifetime_restore_failed == 0u && lifetime_host_io_skipped == 0u) ? 1u : 0u;
}

static void copy_bytes(volatile unsigned char *destination, const unsigned char *source, uint32_t count)
{
    uint32_t index;

    for (index = 0u; index < count; ++index) {
        destination[index] = source[index];
    }
}

static void clear_record(void)
{
    volatile uint32_t *words = (volatile uint32_t *)rec;
    uint32_t index;

    for (index = 0u; index < (uint32_t)(sizeof(*rec) / 4u); ++index) {
        words[index] = 0u;
    }
}

static uint32_t structural_checksum(const volatile Cache1bBfcRecord *value)
{
    const volatile unsigned char *bytes = (const volatile unsigned char *)value;
    uint32_t hash = 2166136261u;
    uint32_t index;

    for (index = 0u; index < (uint32_t)sizeof(*value); ++index) {
        unsigned char byte = (index >= (uint32_t)C1B_REC_STRUCTURAL_CHECKSUM &&
                              index < (uint32_t)C1B_REC_STRUCTURAL_CHECKSUM + 4u)
                                 ? 0u
                                 : bytes[index];
        hash ^= byte;
        hash *= 16777619u;
    }

    return hash;
}

/* Deterministic, distinct per line kind, per row and per word so that a
 * misdirected copy or a stale line is visible in the raw record. */
static uint32_t c1b_pattern(uint32_t kind, uint32_t row, uint32_t index)
{
    uint32_t base = (uint32_t)C1B_PATTERN_BASE | (kind << 12) | (row << 8) | index;

    return base ^ (uint32_t)C1B_PATTERN_XOR;
}

static uint32_t is_kernel_segment(uint32_t address)
{
    return (address >= 0x80000000u && address < 0xA0000000u) ? 1u : 0u;
}

static void finalize_record_in_ram(void)
{
    /* Mirrors the module_stop rule exactly; see update_unload_permission(). */
    rec->unload_permitted =
        (lifetime_restore_failed == 0u && lifetime_host_io_skipped == 0u) ? 1u : 0u;
    rec->structural_checksum = 0u;
    rec->structural_checksum = structural_checksum(rec);
}

static int32_t write_record(void)
{
    int descriptor;
    int write_result;
    int close_result;

    rec->output_open_attempted = 1u;
    descriptor = sceIoOpen(C1B_OUTPUT_PATH, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    rec->output_open_result = descriptor;
    /* The open result is part of the record, so the structural checksum is
     * computed only here, over the exact bytes handed to sceIoWrite. */
    finalize_record_in_ram();
    if (descriptor < 0) {
        lifetime_output_failed = 1u;
        return descriptor;
    }

    write_result = sceIoWrite(descriptor, (const void *)rec, (unsigned int)sizeof(*rec));
    if (write_result != (int)sizeof(*rec)) {
        (void)sceIoClose(descriptor);
        lifetime_output_failed = 1u;
        return write_result < 0 ? write_result : -1;
    }

    close_result = sceIoClose(descriptor);
    if (close_result < 0) {
        lifetime_output_failed = 1u;
        return close_result;
    }

    return 0;
}

static void initialize_record(uint32_t record_address)
{
    static const unsigned char magic[C1B_REC_MAGIC_BYTES] = {'P', 'S', 'P', 'C', '1', 'B', '0', '3'};
    static const unsigned char source_hash[C1B_REC_DIGEST_BYTES + 1] = PSPRECOMP_CACHE1B_BFC_SOURCE_BUNDLE_SHA256;
    static const unsigned char sequence_hash[C1B_REC_DIGEST_BYTES + 1] = PSPRECOMP_CACHE1B_BFC_SEQUENCE_WORDS_SHA256;
    static const unsigned char profile_hash[C1B_REC_DIGEST_BYTES + 1] = PSPRECOMP_CACHE1B_BFC_TRACE_PROFILE_SHA256;

    clear_record();
    copy_bytes(rec->magic, magic, (uint32_t)C1B_REC_MAGIC_BYTES);
    rec->schema_version = (uint32_t)C1B_SCHEMA_VERSION;
    rec->payload_version = PSPRECOMP_CACHE1B_BFC_PAYLOAD_VERSION_NUMBER;
    copy_bytes(rec->source_bundle_sha256, source_hash, (uint32_t)C1B_REC_DIGEST_BYTES);
    copy_bytes(rec->sequence_words_sha256, sequence_hash, (uint32_t)C1B_REC_DIGEST_BYTES);
    copy_bytes(rec->trace_profile_sha256, profile_hash, (uint32_t)C1B_REC_DIGEST_BYTES);

    rec->module_uid = (int32_t)sceKernelGetModuleIdByAddress((const void *)module_start);
    rec->record_address = record_address;
    rec->target_line = (uint32_t)C1B_TARGET_LINE;
    rec->target_a0 = (uint32_t)C1B_TARGET_A0;
    rec->target_word = (uint32_t)C1B_TARGET_WORD;
    rec->set_index_bits = (uint32_t)C1B_SET_INDEX_BITS;
    rec->way_delta = (uint32_t)C1B_WAY_DELTA;
    rec->line_bytes = (uint32_t)C1B_LINE_BYTES;
    rec->expected_config = (uint32_t)C1B_EXPECTED_CONFIG;
    rec->leaf_start = C1B_ADDRESS_OF(psprecomp_cache1b_bfc_leaf_start);
    rec->leaf_end = C1B_ADDRESS_OF(psprecomp_cache1b_bfc_leaf_end);
    rec->row_count = (uint32_t)C1B_ROW_COUNT;
    rec->row_size = (uint32_t)C1B_ROW_SIZE;
    rec->output_open_result = C1B_RESULT_UNATTEMPTED;
    rec->record_size = (uint32_t)sizeof(*rec);
    rec->end_magic = (uint32_t)C1B_RECORD_END_MAGIC;
}

static void initialize_row(uint32_t index, uint32_t a_cached, uint32_t b_cached)
{
    volatile Cache1bBfcRow *row = &rec->rows[index];
    uint32_t word;

    row->a_cached = a_cached;
    row->b_cached = b_cached;
    row->a_uncached = a_cached | (uint32_t)C1B_UNCACHED_BIT;
    row->b_uncached = b_cached | (uint32_t)C1B_UNCACHED_BIT;
    row->row_index = index;
    row->set_index_bits = (uint32_t)C1B_SET_INDEX_BITS;
    row->target_line = (uint32_t)C1B_TARGET_LINE;
    row->target_a0 = (uint32_t)C1B_TARGET_A0;
    row->fatal_stage = (uint32_t)C1B_FATAL_NONE;

    for (word = 0u; word < (uint32_t)C1B_LINE_WORDS; ++word) {
        row->seed_a[word] = c1b_pattern((uint32_t)C1B_PATTERN_SEED_A, index, word);
        row->seed_b[word] = c1b_pattern((uint32_t)C1B_PATTERN_SEED_B, index, word);
        row->dirty_a[word] = c1b_pattern((uint32_t)C1B_PATTERN_DIRTY_A, index, word);
        row->dirty_b[word] = c1b_pattern((uint32_t)C1B_PATTERN_DIRTY_B, index, word);
    }
}

static uint32_t row_restoration_ok(const volatile Cache1bBfcRow *row)
{
    return (row->restored_latch == row->entry_latch &&
            row->restored_taglo == row->saved_taglo &&
            row->restored_taghi == row->saved_taghi &&
            (row->stage_flags & (uint32_t)C1B_STAGE_RESTORED) != 0u)
               ? 1u
               : 0u;
}

static int fail_before_rows(uint32_t stage)
{
    rec->fatal_stage = stage;
    rec->fatal_row = (uint32_t)C1B_ROW_COUNT;
    lifetime_output_result = write_record();
    update_unload_permission();
    return -(int)stage;
}

int module_start(SceSize args, void *argp)
{
    uint32_t record_address;
    uint32_t buffer_address;
    uint32_t aligned_p;
    uint32_t offset;
    uint32_t usable_bytes;
    uint32_t a_cached;
    uint32_t b_cached;
    uint32_t index;
    int32_t output_result;

    (void)args;
    (void)argp;

    lifetime_restore_failed = 0u;
    lifetime_host_io_skipped = 0u;
    lifetime_output_failed = 0u;
    lifetime_output_result = C1B_RESULT_UNATTEMPTED;
    lifetime_unload_permitted = 0u;

    record_address = C1B_ADDRESS_OF(&record);
    buffer_address = C1B_ADDRESS_OF(owned_buffer);
    /* The compiler can prove the link-time alignment of `record` from its
     * aligned attribute and would fold the guard below away.  The guard is
     * about the runtime load base, which the compiler does not know, so make
     * the address opaque and keep the check in the linked payload. */
    __asm__ volatile("" : "+r"(record_address));

    /* The targeted range writeback-invalidate refuses an address or size that
     * is not a whole number of cache lines, and it reports that refusal
     * through a return value the SDK prototype discards.  Refuse to run
     * rather than trust a record whose stale cached copies may survive.  The
     * size is forced by a _Static_assert above; only the module load base can
     * make this fail. */
    if (((record_address | (uint32_t)sizeof(record)) & ((uint32_t)C1B_LINE_BYTES - 1u)) != 0u) {
        lifetime_host_io_skipped = 1u;
        update_unload_permission();
        return -(int)C1B_HOST_FATAL_RECORD_ALIGNMENT;
    }

    /* Drop any cached copies of the record before switching to its uncached
     * alias: the leaf publishes every row word through K1. */
    sceKernelDcacheWritebackInvalidateRange((const void *)&record, (unsigned int)sizeof(record));
    rec = (volatile Cache1bBfcRecord *)C1B_UNCACHED_PTR(&record);

    usable_bytes = C1B_BUFFER_USABLE_BYTES;
    initialize_record(record_address);
    rec->buffer_base = buffer_address;
    rec->buffer_size = usable_bytes;

    if (rec->module_uid < 0) {
        return fail_before_rows((uint32_t)C1B_HOST_FATAL_MODULE_UID);
    }
    if (is_kernel_segment(record_address) == 0u) {
        return fail_before_rows((uint32_t)C1B_HOST_FATAL_RECORD_SEGMENT);
    }
    if (is_kernel_segment(buffer_address) == 0u) {
        return fail_before_rows((uint32_t)C1B_HOST_FATAL_BUFFER_SEGMENT);
    }

    aligned_p = C1B_ALIGN_P(buffer_address);
    rec->buffer_p = aligned_p;
    rec->buffer_end = buffer_address + usable_bytes;

    if (aligned_p < buffer_address || (aligned_p & ((uint32_t)C1B_P_ALIGN - 1u)) != 0u) {
        return fail_before_rows((uint32_t)C1B_HOST_FATAL_BUFFER_ALIGNMENT);
    }
    offset = aligned_p - buffer_address;
    if (offset > usable_bytes ||
        (usable_bytes - offset) < ((uint32_t)C1B_B_OFFSET + (uint32_t)C1B_LINE_BYTES)) {
        return fail_before_rows((uint32_t)C1B_HOST_FATAL_BUFFER_BOUNDS);
    }

    a_cached = aligned_p + (uint32_t)C1B_A_OFFSET;
    b_cached = aligned_p + (uint32_t)C1B_B_OFFSET;
    rec->a_cached = a_cached;
    rec->b_cached = b_cached;
    rec->a_uncached = a_cached | (uint32_t)C1B_UNCACHED_BIT;
    rec->b_uncached = b_cached | (uint32_t)C1B_UNCACHED_BIT;

    if ((a_cached & (uint32_t)C1B_SET_INDEX_MASK) != (b_cached & (uint32_t)C1B_SET_INDEX_MASK) ||
        (a_cached & (uint32_t)C1B_SET_INDEX_MASK) !=
            ((uint32_t)C1B_TARGET_LINE & (uint32_t)C1B_SET_INDEX_MASK) ||
        (a_cached & ((uint32_t)C1B_LINE_BYTES - 1u)) != 0u ||
        (b_cached & ((uint32_t)C1B_LINE_BYTES - 1u)) != 0u ||
        (b_cached - a_cached) != (uint32_t)C1B_WAY_DELTA) {
        return fail_before_rows((uint32_t)C1B_HOST_FATAL_SET_MISMATCH);
    }

    for (index = 0u; index < (uint32_t)C1B_ROW_COUNT; ++index) {
        volatile Cache1bBfcRow *row = &rec->rows[index];

        initialize_row(index, a_cached, b_cached);
        row->host_leaf_called = 1u;
        psprecomp_cache1b_bfc_leaf(C1B_UNCACHED_PTR(row));
        row->host_restore_ok = row_restoration_ok(row);

        if (row->host_restore_ok == 0u) {
            /* Never return into host I/O or unload with an unrestored latch or
             * unrestored tag registers.  The record stays in RAM as evidence. */
            lifetime_restore_failed = 1u;
            lifetime_host_io_skipped = 1u;
            rec->restore_failed = 1u;
            rec->host_io_skipped = 1u;
            rec->fatal_stage = (uint32_t)C1B_HOST_FATAL_RESTORE;
            rec->fatal_row = index;
            rec->completed_rows = index;
            finalize_record_in_ram();
            update_unload_permission();
            return -(int)C1B_HOST_FATAL_RESTORE;
        }

        rec->completed_rows = index + 1u;

        if (row->fatal_stage != (uint32_t)C1B_FATAL_NONE) {
            rec->fatal_stage = row->fatal_stage;
            rec->fatal_row = index;
            break;
        }
    }

    output_result = write_record();
    lifetime_output_result = output_result;
    update_unload_permission();
    if (output_result != 0) {
        return (int)output_result;
    }
    if (rec->fatal_stage != 0u) {
        return -(int)rec->fatal_stage;
    }

    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;

    /* Refuses only for an unsafe machine state; see update_unload_permission(). */
    return lifetime_unload_permitted != 0u ? 0 : C1B_MODULE_STOP_REFUSE;
}
