/* SPDX-License-Identifier: MIT
 * Actual kernel SDK caller; legal allocation calls only, no heap shaping.
 */
#include <stdint.h>
#include <pspkernel.h>
#include <pspsysmem_kernel.h>
PSP_MODULE_INFO("PSPRecompMemoryEdges",PSP_MODULE_KERNEL,1,0);
PSP_MAIN_THREAD_ATTR(0);
PSP_MAIN_THREAD_STACK_SIZE_KB(16);
PSP_HEAP_SIZE_KB(64);
extern void contract_invoke(void *,const uint32_t *,uint32_t *);
#define N_ALLOC 0x237dbd4f
#define N_FREE 0xb6d61d02
#define N_HEAD 0x9d9a5ba1
#define N_TOTAL 0x9697cd32
#define N_MAX 0xe6581468
struct Row {uint32_t nid,result,abi,caller,before_lo,before_hi,after_lo,after_hi,args[5];};
struct Check {uint32_t after_call,address,expected,observed;};
struct Report {
    uint32_t magic,version,done,count,memory_count,error,bytes,model,end,name;
    uint32_t before[8];struct Row rows[24];struct Check memory[4];uint32_t after[8];
};
_Static_assert(sizeof(struct Report)==1416,"Host decoder extent");
volatile struct Report contract_report;
static const char block_name[]="PSPRecomp-edge";
__attribute__((noinline)) void contract_finished(void) {__asm__ volatile("nop" ::: "memory");}
static uint32_t call(uint32_t nid,void *fn,uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e) {
    uint32_t args[5]={a,b,c,d,e},result[2],index=contract_report.count;
    if(index>=24){contract_report.error=1;return 0xffffffff;}
    uint64_t before=sceKernelGetSystemTimeWide();contract_invoke(fn,args,result);
    uint64_t after=sceKernelGetSystemTimeWide();
    volatile struct Row *r=&contract_report.rows[index];
    r->nid=nid;r->result=result[0];r->abi=result[1];r->caller=sceKernelGetThreadId();
    r->before_lo=(uint32_t)before;r->before_hi=(uint32_t)(before>>32);
    r->after_lo=(uint32_t)after;r->after_hi=(uint32_t)(after>>32);
    for(int i=0;i<5;i++)r->args[i]=args[i];
    ++contract_report.count;return result[0];
}
#define TOTAL() call(N_TOTAL,sceKernelPartitionTotalFreeMemSize,2,0,0,0,0)
#define MAXIMUM() call(N_MAX,sceKernelPartitionMaxFreeMemSize,2,0,0,0,0)
#define ALLOC(s,a) call(N_ALLOC,sceKernelAllocPartitionMemory,2,(uint32_t)block_name,2,s,a)
#define HEAD(u) call(N_HEAD,sceKernelGetBlockHeadAddr,u,0,0,0,0)
#define FREE(u) call(N_FREE,sceKernelFreePartitionMemory,u,0,0,0,0)
static void payload(uint32_t address) {
    if(address!=contract_report.end-4096){contract_report.error=2;return;}
    const uint32_t offsets[2]={0,4092};
    for(int i=0;i<2;i++){
        if(contract_report.memory_count>=4){contract_report.error=3;return;}
        uint32_t value=0x715a390c^offsets[i];volatile uint32_t *p=(volatile uint32_t *)(address+offsets[i]);
        *p=value;volatile struct Check *r=&contract_report.memory[contract_report.memory_count++];
        r->after_call=contract_report.count;r->address=address+offsets[i];r->expected=value;r->observed=*p;
    }
}
int main(void) {
    contract_report.magic=0x4d454447;contract_report.version=1;contract_report.bytes=sizeof(contract_report);
    contract_report.model=sceKernelGetModel();contract_report.end=contract_report.model ? 0x0b800000 : 0x0a000000;
    contract_report.name=(uint32_t)block_name;
    for(int i=0;i<8;i++)contract_report.before[i]=contract_report.after[i]=0xa5a5a5a5;
    uint32_t end=contract_report.end;
    TOTAL();MAXIMUM();uint32_t first=ALLOC(4096,end-4096);payload(HEAD(first));
    TOTAL();MAXIMUM();uint32_t unexpected=ALLOC(4096,end-4096);
    /* Retain any unexpectedly successful boundary blocks until all observations
     * finish. Never turn a mismatch into a matching free-space measurement.
     */
    (void)unexpected;FREE(first);HEAD(first);FREE(first);TOTAL();MAXIMUM();
    uint32_t second=ALLOC(4096,end-4096);payload(HEAD(second));HEAD(first);FREE(second);
    ALLOC(8192,end-4096);ALLOC(4096,end);ALLOC(257,end-256);ALLOC(4096,0x0c000000);
    TOTAL();MAXIMUM();HEAD(0x12345678);FREE(0x12345678);
    contract_report.done=1;contract_finished();
    for(;;)sceKernelDelayThread(100000);
    return 0;
}
