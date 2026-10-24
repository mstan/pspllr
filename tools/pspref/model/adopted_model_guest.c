/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <pspkernel.h>
#include <pspsysmem_kernel.h>
PSP_MODULE_INFO("PSPRecompModelContract",PSP_MODULE_KERNEL,1,0);
PSP_MAIN_THREAD_ATTR(0);
PSP_MAIN_THREAD_STACK_SIZE_KB(16);
PSP_HEAP_SIZE_KB(64);
extern void contract_invoke(void *,const uint32_t *,uint32_t *);
struct Row {uint32_t nid,result,abi,caller,before_lo,before_hi,after_lo,after_hi;};
struct Report {uint32_t magic,version,done,count;uint32_t before[8];struct Row rows[2];uint32_t after[8];};
_Static_assert(sizeof(struct Report)==144,"Host observation layout");
volatile struct Report contract_report;
__attribute__((noinline)) void contract_finished(void) {__asm__ volatile("nop" ::: "memory");}
int main(void) {
    contract_report.magic=0x4d4f444c;contract_report.version=1;
    for(int i=0;i<8;++i)contract_report.before[i]=contract_report.after[i]=0xa5a5a5a5;
    for(int i=0;i<2;++i){
        uint32_t args[5]={0},result[2];
        uint64_t before=sceKernelGetSystemTimeWide();
        contract_invoke(sceKernelGetModel,args,result);
        uint64_t after=sceKernelGetSystemTimeWide();
        volatile struct Row *r=&contract_report.rows[i];
        r->nid=0x07c586a1;r->result=result[0];r->abi=result[1];r->caller=sceKernelGetThreadId();
        r->before_lo=(uint32_t)before;r->before_hi=(uint32_t)(before>>32);
        r->after_lo=(uint32_t)after;r->after_hi=(uint32_t)(after>>32);
        ++contract_report.count;
    }
    contract_report.done=1;contract_finished();
    for(;;)sceKernelDelayThread(100000);
    return 0;
}
