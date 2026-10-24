/* SPDX-License-Identifier: MIT
 * Authored caller of the actual adopted SysMem imports. Heap setup uses only
 * public allocation/free calls; no allocator internals or debugger seeds.
 */
#include <stdint.h>
#include <pspkernel.h>
#include "contract_input.h"

PSP_MODULE_INFO("PSPRecompSysMemContract", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
PSP_MAIN_THREAD_STACK_SIZE_KB(16);
/* Leave memory for explicit partition calls instead of the CRT's large heap. */
PSP_HEAP_SIZE_KB(64);

#define N_ALLOC 0x237dbd4f
#define N_FREE 0xb6d61d02
#define N_HEAD 0x9d9a5ba1
#define N_TOTAL 0xf919f628
#define N_MAX 0xa291f107
#define SETUP_LIMIT 128
#define PATTERN 0x715a390c
extern void contract_invoke(void *,const uint32_t *,uint32_t *);

struct Row {
    uint32_t nid,result,abi_mismatch,caller,before_lo,before_hi,after_lo,after_hi,args[5];
};
struct MemoryCheck { uint32_t after_call,address,write,expected,observed; };
struct Report {
    uint32_t magic,version,done,count,setup_count,memory_count,error,bytes;
    uint32_t base,span,residue,name;
    uint32_t guards_before[8];
    struct Row setup[SETUP_LIMIT],rows[35];
    struct MemoryCheck memory[7];
    uint32_t guards_after[8];
};
_Static_assert(sizeof(struct Report)==8728,"Host decoder layout");
volatile struct Report contract_report;
static const char block_name[]="PSPRecomp-sysmem";

__attribute__((noinline)) void contract_finished(void) {
    __asm__ volatile("nop" ::: "memory");
}

static uint32_t call(int setup,uint32_t nid,void *fn,uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e) {
    uint32_t args[5]={a,b,c,d,e},result[2];
    uint32_t index=setup ? contract_report.setup_count : contract_report.count;
    if (index>=(setup ? SETUP_LIMIT : 35)) { contract_report.error=1;return 0xffffffff; }
    uint64_t before=sceKernelGetSystemTimeWide();
    contract_invoke(fn,args,result);
    uint64_t after=sceKernelGetSystemTimeWide();
    volatile struct Row *row=setup ? &contract_report.setup[index] : &contract_report.rows[index];
    row->nid=nid;row->result=result[0];row->abi_mismatch=result[1];row->caller=sceKernelGetThreadId();
    row->before_lo=(uint32_t)before;row->before_hi=(uint32_t)(before>>32);
    row->after_lo=(uint32_t)after;row->after_hi=(uint32_t)(after>>32);
    for(int i=0;i<5;++i)row->args[i]=args[i];
    if(setup)++contract_report.setup_count;else ++contract_report.count;
    return result[0];
}
#define TOTAL(s) call(s,N_TOTAL,sceKernelTotalFreeMemSize,0,0,0,0,0)
#define MAXIMUM(s) call(s,N_MAX,sceKernelMaxFreeMemSize,0,0,0,0,0)
#define ALLOC(s,t,n,x) call(s,N_ALLOC,sceKernelAllocPartitionMemory,2,(uint32_t)block_name,t,n,x)
#define HEAD(s,u) call(s,N_HEAD,sceKernelGetBlockHeadAddr,u,0,0,0,0)
#define FREE(s,u) call(s,N_FREE,sceKernelFreePartitionMemory,u,0,0,0,0)

/* Hold the largest available block, consume any other holes, then release the
 * held block. This makes one extent using only legal guest requests while
 * preserving the ELF/stack/loader allocations. A bounded low/high prelude then
 * selects the reference's observed size and low-address residue modulo 4096.
 */
static int prepare(void) {
    uint32_t largest=MAXIMUM(1),total=TOTAL(1);
    if(largest<CONTRACT_SPAN+4096 || largest>total) { contract_report.error=2;return 0; }
    uint32_t held=ALLOC(1,PSP_SMEM_Low,largest,0);
    if(!held || held>=0x80000000) { contract_report.error=3;return 0; }
    uint32_t base=HEAD(1,held);
    if(largest>0x01800000 || base<0x08800000 || base>0x0a000000-largest || (base&255)) { contract_report.error=4;return 0; }
    for(int holes=0;;++holes) {
        uint32_t left=TOTAL(1);
        if(!left)break;
        if(holes==16) { contract_report.error=5;return 0; }
        uint32_t size=MAXIMUM(1),uid=ALLOC(1,PSP_SMEM_Low,size,0);
        if(!size || !uid || uid>=0x80000000) { contract_report.error=6;return 0; }
    }
    if(FREE(1,held) || TOTAL(1)!=largest || MAXIMUM(1)!=largest) { contract_report.error=7;return 0; }
    uint32_t padding=(CONTRACT_RESIDUE-(base&4095))&4095;
    if(padding) {
        uint32_t uid=ALLOC(1,PSP_SMEM_Low,padding,0);
        if(!uid || uid>=0x80000000 || HEAD(1,uid)!=base) { contract_report.error=8;return 0; }
        base+=padding;largest-=padding;
    }
    uint32_t excess=largest-CONTRACT_SPAN;
    if(excess) {
        uint32_t uid=ALLOC(1,PSP_SMEM_High,excess,0);
        if(!uid || uid>=0x80000000 || HEAD(1,uid)!=base+CONTRACT_SPAN) { contract_report.error=9;return 0; }
    }
    if(TOTAL(1)!=CONTRACT_SPAN || MAXIMUM(1)!=CONTRACT_SPAN) { contract_report.error=10;return 0; }
    contract_report.base=base;return 1;
}

static void memory(uint32_t address,int write_value) {
    if(contract_report.memory_count>=7 || address<contract_report.base ||
       address>contract_report.base+CONTRACT_SPAN-4 || (address&3)) { contract_report.error=11;return; }
    volatile uint32_t *word=(volatile uint32_t *)address;
    if(write_value)*word=PATTERN;
    volatile struct MemoryCheck *r=&contract_report.memory[contract_report.memory_count++];
    r->after_call=contract_report.count;r->address=address;r->write=write_value;
    r->expected=PATTERN;r->observed=*word;
}

int main(void) {
    contract_report.magic=0x534d4558;contract_report.version=1;contract_report.bytes=sizeof(contract_report);
    contract_report.span=CONTRACT_SPAN;contract_report.residue=CONTRACT_RESIDUE;contract_report.name=(uint32_t)block_name;
    for(int i=0;i<8;++i)contract_report.guards_before[i]=contract_report.guards_after[i]=0xa5a5a5a5;
    if(prepare()) {
        TOTAL(0);MAXIMUM(0);
        uint32_t one=ALLOC(0,PSP_SMEM_Low,1,0);memory(HEAD(0,one),1);
        uint32_t second=ALLOC(0,PSP_SMEM_Low,257,0);memory(HEAD(0,second),1);
        TOTAL(0);MAXIMUM(0);FREE(0,one);memory(HEAD(0,second),0);
        HEAD(0,one);FREE(0,one);HEAD(0,0x12345678);FREE(0,0x12345678);FREE(0,second);
        TOTAL(0);MAXIMUM(0);
        uint32_t reused=ALLOC(0,PSP_SMEM_Low,1,0);memory(HEAD(0,reused),1);HEAD(0,one);FREE(0,reused);
        /* This SDK omits names for 3/4; these are the actual reference inputs. */
        const uint32_t types[3]={PSP_SMEM_High,3,4};
        for(int i=0;i<3;++i) {
            uint32_t uid=ALLOC(0,types[i],513,4096);memory(HEAD(0,uid),1);HEAD(0,one);FREE(0,uid);
        }
        TOTAL(0);MAXIMUM(0);
    }
    contract_report.done=1;contract_finished();
    for(;;)sceKernelDelayThread(100000);
    return 0;
}
