/* SPDX-License-Identifier: MIT
 * One paired software-input caller. The owned session supplies a fixed guest-time press/release sequence;
 * contract_waiting is only an observation marker; guest buffers/registers and result flags are never seeded.
 */
#include <stdint.h>
#include <pspkernel.h>
#include <pspctrl.h>
PSP_MODULE_INFO("PSPLLRControllerContract", 0, 1, 0);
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
volatile struct {
    uint32_t magic, phase, done, bytes;
    struct Row rows[6];
} contract_report;
__attribute__((noinline, used)) void contract_waiting(void) { __asm__ volatile("nop" ::: "memory"); }
__attribute__((noinline, used)) void contract_finished(void) { __asm__ volatile("nop" ::: "memory"); }
static void invoke(void *fn, uint32_t a, uint32_t b, volatile uint32_t *result) {
    uint32_t args[5] = {a, b, 0, 0, 0}, out[2];
    contract_invoke(fn, args, out);
    result[0] = out[0]; result[1] = out[1];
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
    contract_report.done = 1;
    contract_finished();
    for (;;) sceKernelDelayThread(100000);
    return 0;
}
