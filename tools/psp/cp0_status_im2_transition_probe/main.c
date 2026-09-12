#include <stdint.h>
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspmodulemgr.h>
#include "build_id.h"

PSP_MODULE_INFO("psprecomp_c0i2t", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START, 1, 0);
enum { RECORD_END_MAGIC = 0x54494D53u, RECORD_SIZE = 264u };
typedef struct Cp0StatusIm2TransitionRecord {
    unsigned char magic[8]; uint32_t schema_version; uint32_t payload_version;
    unsigned char source_bundle_sha256[64]; unsigned char profile_sha256[64];
    int32_t module_uid; uint32_t phase; uint32_t fatal_stage;
    uint32_t entry_irq, entry_status, entry_cause, entry_count;
    uint32_t clear_requested, clear_status_0nop, clear_cause_0nop, clear_count_0nop;
    uint32_t clear_status_4nop, clear_cause_4nop, clear_count_4nop;
    uint32_t set_requested, set_status_0nop, set_cause_0nop, set_count_0nop;
    uint32_t set_status_4nop, set_cause_4nop, set_count_4nop;
    uint32_t restored_status, restored_cause, restored_count;
    uint32_t final_irq, final_status, final_cause, final_count;
    uint32_t record_size, end_magic;
} Cp0StatusIm2TransitionRecord;
typedef char record_size_must_match[(sizeof(Cp0StatusIm2TransitionRecord) == RECORD_SIZE) ? 1 : -1];
int module_start(SceSize args, void *argp);
extern void cp0_status_im2_transition_probe_leaf(Cp0StatusIm2TransitionRecord *record);
static Cp0StatusIm2TransitionRecord record;
static void copy_bytes(unsigned char *out, const unsigned char *in, uint32_t count) { uint32_t i; for (i = 0; i < count; ++i) out[i] = in[i]; }
static void initialize_record(void) {
    static const unsigned char magic[8] = {'P','S','P','C','0','I','2','T'};
    static const unsigned char source[65] = PSPRECOMP_CP0_STATUS_IM2_TRANSITION_SOURCE_BUNDLE_SHA256;
    static const unsigned char profile[65] = PSPRECOMP_CP0_STATUS_IM2_TRANSITION_PROFILE_SHA256;
    uint32_t *words = (uint32_t *)&record; uint32_t i;
    for (i = 0; i < sizeof(record) / sizeof(uint32_t); ++i) words[i] = 0;
    copy_bytes(record.magic, magic, 8); record.schema_version = 1; record.payload_version = 1;
    copy_bytes(record.source_bundle_sha256, source, 64); copy_bytes(record.profile_sha256, profile, 64);
    record.module_uid = sceKernelGetModuleIdByAddress((const void *)module_start);
    record.record_size = sizeof(record); record.end_magic = RECORD_END_MAGIC;
}
static int write_record(void) {
    int fd = sceIoOpen("host0:/psprecomp_cp0_status_im2_transition_v1.bin", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    int written; int closed;
    if (fd < 0) return fd;
    written = sceIoWrite(fd, &record, sizeof(record)); closed = sceIoClose(fd);
    if (written != (int)sizeof(record)) return written < 0 ? written : -1;
    return closed < 0 ? closed : 0;
}
int module_start(SceSize args, void *argp) { (void)args; (void)argp; initialize_record(); if (record.module_uid < 0) return record.module_uid; cp0_status_im2_transition_probe_leaf(&record); return write_record(); }
int module_stop(SceSize args, void *argp) { (void)args; (void)argp; return 0; }
