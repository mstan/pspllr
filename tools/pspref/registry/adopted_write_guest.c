/* SPDX-License-Identifier: MIT
 * Authored caller of the actual adopted Registry imports, with explicit input
 * buffers and before/after windows. No debugger RAM/register writes.
 */
#include <stdint.h>
#include <pspkernel.h>
#include <pspreg.h>
#include "contract_input.h"
PSP_MODULE_INFO("PSPRecompRegistryContract",0,1,0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
PSP_MAIN_THREAD_STACK_SIZE_KB(16);
PSP_HEAP_SIZE_KB(64);
extern void contract_invoke(void *,const uint32_t *,uint32_t *);
static uint32_t caller_frame[512];
struct Row {
    uint32_t nid,result,abi,caller,before_lo,before_hi,after_lo,after_hi,args[5],offset;
    uint8_t before[328],after[328];
};
struct Report {
    uint32_t magic,version,done,count,error,bytes,frame,value;
    uint32_t guards_before[8];
    struct Row rows[14];
    uint32_t guards_after[8];
};
_Static_assert(sizeof(struct Report)==10064,"Host report layout");
volatile struct Report contract_report;
__attribute__((noinline)) void contract_finished(void) { __asm__ volatile("nop" ::: "memory"); }
__attribute__((noinline,used)) void contract_call_finished(void) { __asm__ volatile("nop" ::: "memory"); }
#define W(o,v) (caller_frame[(o)/4]=(v))
#define A(o) ((uint32_t)caller_frame+(o))
static void string_at(unsigned offset,const char *s) {
    uint8_t *p=(uint8_t *)caller_frame+offset;
    do {*p++=(uint8_t)*s;} while(*s++);
}
static uint32_t call(uint32_t nid,void *fn,unsigned offset,uint32_t a,uint32_t b,uint32_t c,uint32_t d) {
    if(contract_report.count>=14 || offset>sizeof(caller_frame)-328) {contract_report.error=1;return 0xffffffff;}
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
#define GET(label_offset,capacity) call(0x30be0259,sceRegGetKeyValueByName,0x230,CAT,A(label_offset),A(0x2c0),capacity)
int main(void) {
    contract_report.magic=0x52474558;contract_report.version=1;contract_report.bytes=sizeof(contract_report);
    contract_report.frame=(uint32_t)caller_frame;contract_report.value=CONTRACT_VALUE;
    for(int i=0;i<8;++i)contract_report.guards_before[i]=contract_report.guards_after[i]=0xa5a5a5a5;
    W(0x10,1);W(0x118,1);W(0x11c,1);W(0x134,0x5a17c0de);
    string_at(0x180,"/CONFIG/PHOTO");W(0x1c0,0xa11ce001);
    string_at(0x240,"slideshow_speed");W(0x2c0,0xa55aa501);W(0x300,0xa55aa502);
    string_at(0x380,"__psprecomp_missing_key__");W(0x3c0,0xa11ce011);W(0x3c4,0xa11ce022);W(0x400,0xa55aa503);
    if(call(0x92e41280,sceRegOpenRegistry,0,A(0x10),2,A(0x134),0)) {contract_report.error=2;goto done;}
    if(call(0x1d8a762e,sceRegOpenCategory,0x170,ROOT,A(0x180),2,A(0x1c0))) {contract_report.error=3;goto done;}
    if(call(0xc5768d02,sceRegGetKeyInfoByName,0x230,CAT,A(0x240),A(0x280),A(0x284))) {contract_report.error=4;goto done;}
    GET(0x240,4);
#if !CONTRACT_READ_ONLY
    W(0x300,CONTRACT_VALUE);
    call(0x17768e14,sceRegSetKeyValue,0x230,CAT,A(0x240),A(0x300),4);
    W(0x2c0,0xa55aa501);GET(0x240,4);
    call(0x0d69bf40,sceRegFlushCategory,0x170,CAT,0,0,0);
    call(0x39461b4d,sceRegFlushRegistry,0,ROOT,0,0,0);
    W(0x2c0,0xa55aa501);GET(0x240,4);
#endif
    W(0x300,0xa55aa502);
    call(0x30be0259,sceRegGetKeyValueByName,0x230,CAT,A(0x240),A(0x300),2);
    call(0xc5768d02,sceRegGetKeyInfoByName,0x370,CAT,A(0x380),A(0x3c0),A(0x3c4));
    call(0x30be0259,sceRegGetKeyValueByName,0x370,CAT,A(0x380),A(0x400),4);
    call(0x0cae832b,sceRegCloseCategory,0x170,CAT,0,0,0);
    call(0xfa8a5739,sceRegCloseRegistry,0,ROOT,0,0,0);
done:
    contract_report.done=1;contract_finished();
    for(;;)sceKernelDelayThread(100000);
    return 0;
}
