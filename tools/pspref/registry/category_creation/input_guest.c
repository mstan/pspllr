/* SPDX-License-Identifier: MIT
 * Finite DIR writer/fresh-reader. Actual guest imports, no outcome injection.
 */
#include <stdint.h>
#include <pspkernel.h>
#include <pspreg.h>
#ifndef CONTRACT_READ_ONLY
#define CONTRACT_READ_ONLY 0
#endif
PSP_MODULE_INFO("PSPLLRRegistryDir",0,1,0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
PSP_MAIN_THREAD_STACK_SIZE_KB(16);
PSP_HEAP_SIZE_KB(64);
extern void contract_invoke(void *,const uint32_t *,uint32_t *);
static uint32_t caller_frame[512];
struct Row {
    uint32_t nid,result,abi,caller,before_lo,before_hi,after_lo,after_hi,args[5],offset;
    uint8_t before[328],after[328];
};
volatile struct {
    uint32_t magic,version,done,count,error,bytes,frame,value;
    uint32_t guards_before[8];
    struct Row rows[40];
    uint32_t guards_after[8];
} contract_report;
_Static_assert(sizeof(contract_report)==28576,"unchanged SDK report layout");
__attribute__((noinline,used)) void contract_waiting(void) { __asm__ volatile("nop" ::: "memory"); }
__attribute__((noinline,used)) void contract_call_finished(void) { __asm__ volatile("nop" ::: "memory"); }
__attribute__((noinline,used)) void contract_finished(void) { __asm__ volatile("nop" ::: "memory"); }
#define W(o,v) (caller_frame[(o)/4]=(v))
#define A(o) ((uint32_t)caller_frame+(o))
static void string_at(unsigned offset,const char *s) {
    uint8_t *p=(uint8_t *)caller_frame+offset;
    unsigned length=0;while(s[length])++length;
    unsigned padded=(length+4)&~3u;
    for(unsigned i=0;i<padded;++i)p[i]=i<length?(uint8_t)s[i]:0;
}
static uint32_t call(uint32_t nid,void *fn,unsigned offset,uint32_t a,uint32_t b,uint32_t c,uint32_t d) {
    if(contract_report.count>=40 || offset>sizeof(caller_frame)-328) {contract_report.error=1;return 0xffffffff;}
    volatile struct Row *r=&contract_report.rows[contract_report.count];
    uint32_t args[5]={a,b,c,d,0},result[2];r->nid=nid;r->offset=offset;
    for(int i=0;i<5;++i)r->args[i]=args[i];
    for(int i=0;i<328;++i)r->before[i]=((uint8_t *)caller_frame)[offset+i];
    uint64_t before=sceKernelGetSystemTimeWide();
    contract_invoke(fn,args,result);
    uint64_t after=sceKernelGetSystemTimeWide();
    r->result=result[0];r->abi=result[1];r->caller=sceKernelGetThreadId();
    r->before_lo=(uint32_t)before;r->before_hi=(uint32_t)(before>>32);
    r->after_lo=(uint32_t)after;r->after_hi=(uint32_t)(after>>32);
    for(int i=0;i<328;++i)r->after[i]=((uint8_t *)caller_frame)[offset+i];
    ++contract_report.count;contract_call_finished();return result[0];
}

#define ROOT caller_frame[0x134/4]
#define CAT caller_frame[0x1c0/4]
int main(void) {
    contract_report.magic=0x52474558;contract_report.version=2;
    contract_report.bytes=sizeof(contract_report);contract_report.frame=(uint32_t)caller_frame;
    contract_report.value=CONTRACT_READ_ONLY;
    for(unsigned i=0;i<8;++i)contract_report.guards_before[i]=contract_report.guards_after[i]=0xa5a5a5a5;
    for(unsigned i=0;i<sizeof(caller_frame);++i)((uint8_t *)caller_frame)[i]=0;
    W(0x10,1);W(0x118,1);W(0x11c,1);W(0x134,0x5a17c0de);
    string_at(0x180,"/CONFIG/PHOTO/__pspllr_c54");W(0x1c0,0xa11ce001);
    string_at(0x240,"__pspllr_i54");W(0x280,0xa11ce011);W(0x284,0xa11ce022);
    contract_waiting();
    if(call(0x92e41280,sceRegOpenRegistry,0,A(0x10),2,A(0x134),0)) { contract_report.error=2;goto done; }
    if(call(0x1d8a762e,sceRegOpenCategory,0x170,ROOT,A(0x180),(CONTRACT_READ_ONLY?2:1),A(0x1c0))) {
        contract_report.error=3;
    } else {
#if CONTRACT_READ_ONLY
        call(0xc5768d02,sceRegGetKeyInfoByName,0x230,CAT,A(0x240),A(0x280),A(0x284));
#else
        call(0x57641a81,sceRegCreateKey,0x230,CAT,A(0x240),REG_TYPE_INT,4);
        call(0xc5768d02,sceRegGetKeyInfoByName,0x230,CAT,A(0x240),A(0x280),A(0x284));
        call(0x0d69bf40,sceRegFlushCategory,0x170,CAT,0,0,0);
        call(0x39461b4d,sceRegFlushRegistry,0,ROOT,0,0,0);
#endif
        call(0x0cae832b,sceRegCloseCategory,0x170,CAT,0,0,0);
    }
    call(0xfa8a5739,sceRegCloseRegistry,0,ROOT,0,0,0);
done:
    contract_report.done=1;contract_finished();
    for (;;) { sceKernelDelayThread(100000); }
    return 0;
}
