/* SPDX-License-Identifier: MIT
 * One paired software-input caller. The owned session supplies a fixed guest-time press/release sequence;
 * contract_waiting is only an observation marker. The SDK initializes guards
 * and ABI sentinels normally; the observer does not patch guest memory/registers.
 */
#include <stdint.h>
#include <pspkernel.h>
#include <pspctrl.h>
#include <pspmodulemgr.h>
#include <string.h>
PSP_MODULE_INFO("PSPLLRControllerLifetime", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
PSP_MAIN_THREAD_STACK_SIZE_KB(16);
PSP_HEAP_SIZE_KB(64);
extern void contract_invoke(void *, const uint32_t *, uint32_t *);
struct Row {
    uint32_t mode_result, mode_abi, cycle_result, cycle_abi;
    uint32_t read_result, read_abi, peek_result, peek_abi;
    uint32_t before_us, after_us;
    uint32_t low_guard[4];
    SceCtrlData positive, negative;
    uint32_t high_guard[4];
};
struct Call { uint32_t result, abi; };
struct Lifecycle {
    uint32_t stage, found, before_id, after_id, query_count, list_count;
    struct Call list, stop, unload, load, start, query_unloaded, query_loaded;
    uint32_t stop_status_before, stop_status_after, start_status_before, start_status_after;
    uint32_t low_guard[4];
    SceUID ids[32];
    struct Call query[32];
    SceKernelModuleInfo before, after;
    struct Row sample;
    uint32_t high_guard[4];
};
volatile struct {
    uint32_t magic, phase, done, bytes;
    struct Row rows[6];
    struct Lifecycle lifecycle;
} contract_report;
_Static_assert(sizeof(contract_report) == 1448, "fixed SDK report layout");
__attribute__((noinline, used)) void contract_waiting(void) { __asm__ volatile("nop" ::: "memory"); }
__attribute__((noinline, used)) void contract_finished(void) { __asm__ volatile("nop" ::: "memory"); }
static void invoke(void *fn, uint32_t a, uint32_t b, volatile uint32_t *result) {
    uint32_t args[5] = {a, b, 0, 0, 0}, out[2];
    contract_invoke(fn, args, out);
    result[0] = out[0]; result[1] = out[1];
}
static void invoke5(void *fn, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, volatile struct Call *result) {
    uint32_t args[5] = {a,b,c,d,e}, out[2];
    contract_invoke(fn, args, out); result->result = out[0]; result->abi = out[1];
}
static void lifecycle(void) {
    volatile struct Lifecycle *l = &contract_report.lifecycle;
    for (unsigned n=0;n<sizeof(*l);++n) ((volatile uint8_t *)l)[n]=0xa5;
    l->stage=1; l->found=0; l->before_id=0; l->after_id=0; l->query_count=0; l->list_count=0;
    invoke5(sceKernelGetModuleIdList,(uint32_t)l->ids,sizeof(l->ids),(uint32_t)&l->list_count,0,0,&l->list);
    if ((int32_t)l->list.result>=0 && l->list_count<=32) {
        for (unsigned n=0;n<l->list_count;++n) {
            l->before.size=sizeof(l->before);
            invoke5(sceKernelQueryModuleInfo,l->ids[n],(uint32_t)&l->before,0,0,0,&l->query[n]);
            l->query_count=n+1;
            if ((int32_t)l->query[n].result>=0 && !strncmp((const char *)l->before.name,"sceController_Service",sizeof(l->before.name))) {
                l->found=1; l->before_id=l->ids[n]; break;
            }
        }
    }
    if (l->found) {
        l->stage=2; invoke5(sceKernelLoadModule,(uint32_t)"flash0:/kd/ctrl.prx",0,0,0,0,&l->load); invoke(sceCtrlSetSamplingCycle,0,0,&l->sample.cycle_result); contract_waiting(); l->stop_status_before=0x5a17c0de; l->stop_status_after=l->stop_status_before;
        invoke5(sceKernelStopModule,l->before_id,0,0,(uint32_t)&l->stop_status_after,0,&l->stop);
        if ((int32_t)l->stop.result>=0) {
            l->stage=3;
            invoke5(sceKernelUnloadModule,l->before_id,0,0,0,0,&l->unload);
            if ((int32_t)l->unload.result>=0) {
                l->after.size=sizeof(l->after);
                invoke5(sceKernelQueryModuleInfo,l->before_id,(uint32_t)&l->after,0,0,0,&l->query_unloaded);
                l->stage=4; contract_waiting(); sceKernelDelayThread(25000);
                invoke5(sceKernelLoadModule,(uint32_t)"flash0:/kd/ctrl.prx",0,0,0,0,&l->load);
                if ((int32_t)l->load.result>0) {
                    l->after_id=l->load.result; l->after.size=sizeof(l->after);
                    invoke5(sceKernelQueryModuleInfo,l->after_id,(uint32_t)&l->after,0,0,0,&l->query_loaded);
                    l->stage=5; contract_waiting(); l->start_status_before=0x5a17c0de; l->start_status_after=l->start_status_before;
                    invoke5(sceKernelStartModule,l->after_id,0,0,(uint32_t)&l->start_status_after,0,&l->start);
                }
            }
        }
    }
    // Native default has no original module: retain genuine query output and only sample.
    // Rejected lifecycle operations are retained, never replaced with fixture success.
    l->stage=6; contract_waiting();
    l->sample.before_us=(uint32_t)sceKernelGetSystemTimeWide();
    invoke(sceCtrlReadBufferPositive,(uint32_t)&l->sample.positive,1,&l->sample.read_result);
    invoke(sceCtrlPeekBufferNegative,(uint32_t)&l->sample.negative,1,&l->sample.peek_result);
    l->sample.after_us=(uint32_t)sceKernelGetSystemTimeWide(); l->stage=7;
}
int main(void) {
    contract_report.magic = 0x4354524c;
    contract_report.bytes = sizeof(contract_report);
    for (unsigned i = 0; i < 6; ++i) {
        volatile struct Row *row = &contract_report.rows[i];
        for (unsigned n = 0; n < sizeof(*row); ++n) ((volatile uint8_t *)row)[n] = 0xa5;
        invoke(sceCtrlSetSamplingMode, i < 3 ? 0 : 1, 0, &row->mode_result);
        invoke(sceCtrlSetSamplingCycle, i < 4 ? 0 : 5555, 0, &row->cycle_result);
        contract_report.phase = i;
        contract_waiting();
        while (sceKernelGetSystemTimeWide() < (int64_t)(i + 1) * 500000) sceKernelDelayThread(1000);
        row->before_us = (uint32_t)sceKernelGetSystemTimeWide();
        invoke(sceCtrlReadBufferPositive, (uint32_t)&row->positive, 1, &row->read_result);
        invoke(sceCtrlPeekBufferNegative, (uint32_t)&row->negative, 1, &row->peek_result);
        row->after_us = (uint32_t)sceKernelGetSystemTimeWide();
    }
    lifecycle();
    contract_report.done = 1;
    contract_finished();
    for (;;) sceKernelDelayThread(100000);
    return 0;
}
