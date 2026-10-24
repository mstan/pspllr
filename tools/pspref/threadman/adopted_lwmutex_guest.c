/* SPDX-License-Identifier: MIT
 * Authored guest caller for the adopted XMB kernel. Results stay in guest RAM;
 * this is neither a host model nor an implementation of the mutex operations.
 */
#include <stdint.h>
#include <pspkernel.h>

PSP_MODULE_INFO("PSPRecompMutexContract", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
PSP_MAIN_THREAD_STACK_SIZE_KB(16);

#define contract_thread sceKernelGetThreadId
#define contract_create sceKernelCreateLwMutex
#define contract_delete sceKernelDeleteLwMutex
#define contract_try sceKernelTryLockLwMutex
#define contract_lock sceKernelLockLwMutex
#define contract_unlock sceKernelUnlockLwMutex
extern void contract_invoke(void *, const uint32_t *, uint32_t *);

struct Row {
    uint32_t result, abi_mismatch, workarea[8], guards[8], caller;
    uint32_t before_lo, before_hi, after_lo, after_hi;
    uint32_t args[5];
};
struct Report {
    uint32_t magic, version, done, count, workarea_address, name_address;
    struct Row rows[15];
};
volatile struct Report contract_report;
static uint32_t guarded[16] __attribute__((aligned(16)));
static const char mutex_name[] = "PSPRecomp-lwmutex";

__attribute__((noinline)) void contract_finished(void) {
    __asm__ volatile("nop" ::: "memory");
}

static void call(void *fn, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    uint32_t args[5] = {a,b,c,d,e}, result[2];
    uint64_t before=sceKernelGetSystemTimeWide();
    contract_invoke(fn,args,result);
    uint64_t after=sceKernelGetSystemTimeWide();
    volatile struct Row *r=&contract_report.rows[contract_report.count];
    r->result=result[0]; r->abi_mismatch=result[1];
    for (int i=0;i<8;++i) r->workarea[i]=guarded[i+4];
    for (int i=0;i<4;++i) { r->guards[i]=guarded[i]; r->guards[i+4]=guarded[i+12]; }
    r->caller=(uint32_t)contract_thread();
    r->before_lo=(uint32_t)before; r->before_hi=(uint32_t)(before>>32);
    r->after_lo=(uint32_t)after; r->after_hi=(uint32_t)(after>>32);
    for (int i=0;i<5;++i) r->args[i]=args[i];
    ++contract_report.count;
}

int main(void) {
    uint32_t area=(uint32_t)&guarded[4], name=(uint32_t)mutex_name;
    for (int i=0;i<16;++i) guarded[i]=0xa5a5a5a5;
    contract_report.magic=0x4c574d58; contract_report.version=1;
    contract_report.workarea_address=area; contract_report.name_address=name;
    call(contract_thread,0,0,0,0,0);
    call(contract_create,area,name,0,0,0);
    call(contract_try,area,1,0,0,0);
    call(contract_try,area,1,0,0,0);
    call(contract_unlock,area,2,0,0,0);
    call(contract_unlock,area,1,0,0,0);
    call(contract_unlock,area,1,0,0,0);
    call(contract_delete,area,0,0,0,0);
    call(contract_try,area,1,0,0,0);
    call(contract_delete,area,0,0,0,0);
    call(contract_create,area,name,0x200,2,0);
    call(contract_lock,area,3,0,0,0);
    call(contract_unlock,area,2,0,0,0);
    call(contract_unlock,area,3,0,0,0);
    call(contract_delete,area,0,0,0,0);
    contract_report.done=1;
    contract_finished();
    /* A natural wait leaves the completed report stable for read-only capture. */
    for (;;) sceKernelDelayThread(100000);
    return 0;
}
