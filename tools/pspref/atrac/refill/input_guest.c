/* SPDX-License-Identifier: MIT
 * Finite ATRAC3 partial-buffer caller over ordinary guest file I/O.
 * No expected API outcome, PCM, context ID or stream pointer is injected.
 * contract_waiting follows real AV-module initialization and initial file read;
 * contract_finished seals one bounded report, even after a genuine API error.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspatrac3.h>
#include <psputility.h>
PSP_MODULE_INFO("PSPLLRAtracRefill", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
PSP_MAIN_THREAD_STACK_SIZE_KB(16);
PSP_HEAP_SIZE_KB(64);
#define SLOTS 128u
#define CAPACITY 4096u
#define INITIAL 2048u
#define PCM_SAMPLES 1024u
#define SENTINEL 0x5a17c0deu
extern void contract_invoke(void *, const uint32_t *, uint32_t *);
struct Call { uint32_t args[5], result, abi; };
struct StreamOut { uint32_t low[4], pointer, available, offset, high[4]; };
struct DecodeOut { uint32_t low[4]; int32_t samples, finish, remaining; uint32_t high[4]; };
struct Row {
    uint32_t ordinal, stage, before_us, after_us, requested, copied, pcm_bytes, reserved;
    struct Call info, seek, read, add, decode;
    struct StreamOut stream;
    struct DecodeOut output;
    uint32_t stream_low[16], stream_high[16];
};
struct Pcm { uint32_t low[16]; uint16_t data[PCM_SAMPLES*2]; uint32_t high[16]; };
volatile struct {
    uint32_t magic, phase, done, bytes, version, operation, reason, rows;
    uint32_t input_bytes, riff_bytes, format, channels, rate, block_align, data_offset, data_bytes;
    uint32_t initial_bytes, capacity, pcm_capacity_samples, atrac_id;
    uint32_t decode_successes, refill_successes, refilled_bytes, furthest_file_end;
    uint32_t stream_address, stream_bytes, row_offset, pcm_offset, slots, guard_words, reserved0, reserved1;
    struct Call utility_codec, utility_atrac, open, file_end, file_start, initial_read, setup, release, close;
    uint32_t padding;
    struct Row row[SLOTS];
    struct Pcm pcm[SLOTS];
} contract_report __attribute__((aligned(64)));
volatile struct { uint32_t low[16]; uint8_t data[CAPACITY]; uint32_t high[16]; }
    contract_stream __attribute__((aligned(64)));
_Static_assert(sizeof(struct Call)==28, "fixed actual-call layout");
_Static_assert(sizeof(struct Row)==388, "fixed row layout");
_Static_assert(offsetof(__typeof__(contract_report),row)==384, "fixed row offset");
_Static_assert(offsetof(__typeof__(contract_report),pcm)==50048, "fixed PCM offset");
_Static_assert(sizeof(contract_report)==590720, "bounded final report");
_Static_assert(sizeof(contract_stream)==4224, "guarded partial-buffer size");
__attribute__((noinline,used)) void contract_waiting(void) { __asm__ volatile("nop" ::: "memory"); }
__attribute__((noinline,used)) void contract_finished(void) { __asm__ volatile("nop" ::: "memory"); }
static void invoke(void *fn, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, volatile struct Call *call) {
    uint32_t args[5]={a,b,c,d,e}, out[2];
    for (unsigned i=0;i<5;++i) call->args[i]=args[i];
    contract_invoke(fn,args,out); call->result=out[0]; call->abi=out[1];
}
static uint32_t u16le(unsigned off) { return contract_stream.data[off] | (uint32_t)contract_stream.data[off+1]<<8; }
static uint32_t u32le(unsigned off) { return u16le(off) | u16le(off+2)<<16; }
static void guards(volatile struct Row *row) {
    for (unsigned i=0;i<16;++i) { row->stream_low[i]=contract_stream.low[i]; row->stream_high[i]=contract_stream.high[i]; }
}
int main(void) {
    int fd=-1, atrac=-1;
    memset((void *)&contract_report,0xa5,sizeof(contract_report));
    memset((void *)&contract_stream,0xa5,sizeof(contract_stream));
    contract_report.magic=0x41545246; contract_report.version=1;
    contract_report.bytes=sizeof(contract_report); contract_report.phase=1;
    contract_report.done=0; contract_report.operation=0; contract_report.reason=0;
    contract_report.rows=0; contract_report.decode_successes=0; contract_report.refill_successes=0;
    contract_report.refilled_bytes=0; contract_report.furthest_file_end=0;
    contract_report.capacity=CAPACITY; contract_report.initial_bytes=INITIAL;
    contract_report.pcm_capacity_samples=PCM_SAMPLES; contract_report.slots=SLOTS; contract_report.guard_words=16;
    contract_report.stream_address=(uint32_t)&contract_stream; contract_report.stream_bytes=sizeof(contract_stream);
    contract_report.row_offset=offsetof(__typeof__(contract_report),row);
    contract_report.pcm_offset=offsetof(__typeof__(contract_report),pcm);
    contract_report.operation=1;
    invoke(sceUtilityLoadAvModule,PSP_AV_MODULE_AVCODEC,0,0,0,0,&contract_report.utility_codec);
    invoke(sceUtilityLoadAvModule,PSP_AV_MODULE_ATRAC3PLUS,0,0,0,0,&contract_report.utility_atrac);
    contract_report.operation=2;
    invoke(sceIoOpen,(uint32_t)"ms0:/encoded-input.bin",PSP_O_RDONLY,0,0,0,&contract_report.open);
    fd=(int32_t)contract_report.open.result;
    if (fd<0) { contract_report.reason=1; goto finished; }
    invoke(sceIoLseek32,fd,0,PSP_SEEK_END,0,0,&contract_report.file_end);
    if ((int32_t)contract_report.file_end.result<76) { contract_report.reason=1; goto finished; }
    contract_report.input_bytes=contract_report.file_end.result;
    invoke(sceIoLseek32,fd,0,PSP_SEEK_SET,0,0,&contract_report.file_start);
    invoke(sceIoRead,fd,(uint32_t)contract_stream.data,INITIAL,0,0,&contract_report.initial_read);
    if (contract_report.file_start.result!=0 || contract_report.initial_read.result!=INITIAL) { contract_report.reason=1; goto finished; }
    contract_report.riff_bytes=u32le(4)+8;
    contract_report.format=u16le(20); contract_report.channels=u16le(22);
    contract_report.rate=u32le(24); contract_report.block_align=u16le(32);
    contract_report.data_offset=76; contract_report.data_bytes=u32le(72);
    // This fixture admits only the already retained ATRAC3/stereo RIFF shape;
    // it does not guess a decoder's output capacity for a different codec.
    if (u32le(0)!=0x46464952 || u32le(8)!=0x45564157 || u32le(12)!=0x20746d66 ||
        u32le(16)!=32 || u32le(68)!=0x61746164 || contract_report.format!=0x270 ||
        contract_report.channels!=2 || contract_report.riff_bytes!=contract_report.input_bytes ||
        contract_report.data_bytes>contract_report.input_bytes-76) {
        contract_report.reason=2; goto finished;
    }
    contract_report.phase=2; contract_report.operation=3;
    contract_waiting();
    invoke(sceAtracSetHalfwayBufferAndGetID,(uint32_t)contract_stream.data,INITIAL,CAPACITY,0,0,&contract_report.setup);
    atrac=(int32_t)contract_report.setup.result; contract_report.atrac_id=(uint32_t)atrac;
    if (atrac<0) { contract_report.reason=3; goto finished; }
    contract_report.phase=3;
    for (unsigned i=0;i<SLOTS;++i) {
        volatile struct Row *row=&contract_report.row[i];
        row->ordinal=i; row->stage=0; row->requested=0; row->copied=0; row->pcm_bytes=0;
        row->before_us=(uint32_t)sceKernelGetSystemTimeWide();
        contract_report.rows=i+1; contract_report.operation=4;
        row->stream.pointer=row->stream.available=row->stream.offset=SENTINEL;
        row->stage|=1;
        invoke(sceAtracGetStreamDataInfo,atrac,(uint32_t)&row->stream.pointer,(uint32_t)&row->stream.available,(uint32_t)&row->stream.offset,0,&row->info);
        if ((int32_t)row->info.result<0) { contract_report.reason=4; goto row_finished; }
        if (row->stream.available) {
            const uint32_t begin=(uint32_t)contract_stream.data, pointer=row->stream.pointer;
            // Validate the ENTIRE returned writable range before guest file I/O.
            if (pointer<begin || pointer-begin>CAPACITY || row->stream.available>CAPACITY-(pointer-begin) ||
                row->stream.offset>contract_report.input_bytes) { contract_report.reason=5; goto row_finished; }
            uint32_t n=contract_report.input_bytes-row->stream.offset;
            if (n>row->stream.available) n=row->stream.available;
            row->requested=n;
            if (n) {
                contract_report.operation=5; row->stage|=2;
                invoke(sceIoLseek32,fd,row->stream.offset,PSP_SEEK_SET,0,0,&row->seek);
                if (row->seek.result!=row->stream.offset) { contract_report.reason=1; goto row_finished; }
                row->stage|=4;
                invoke(sceIoRead,fd,pointer,n,0,0,&row->read);
                if ((int32_t)row->read.result<0 || row->read.result>n) { contract_report.reason=1; goto row_finished; }
                row->copied=row->read.result;
                contract_report.operation=6; row->stage|=8;
                invoke(sceAtracAddStreamData,atrac,row->copied,0,0,0,&row->add);
                if ((int32_t)row->add.result<0) { contract_report.reason=6; goto row_finished; }
                ++contract_report.refill_successes; contract_report.refilled_bytes+=row->copied;
                if (contract_report.furthest_file_end<row->stream.offset+row->copied)
                    contract_report.furthest_file_end=row->stream.offset+row->copied;
            }
        }
        contract_report.operation=7;
        row->output.samples=row->output.finish=row->output.remaining=(int32_t)SENTINEL;
        row->stage|=16;
        invoke(sceAtracDecodeData,atrac,(uint32_t)contract_report.pcm[i].data,(uint32_t)&row->output.samples,
               (uint32_t)&row->output.finish,(uint32_t)&row->output.remaining,&row->decode);
        if ((int32_t)row->decode.result<0) { contract_report.reason=7; goto row_finished; }
        if (row->output.samples<0 || row->output.samples>(int32_t)PCM_SAMPLES) { contract_report.reason=8; goto row_finished; }
        row->pcm_bytes=(uint32_t)row->output.samples*2*sizeof(uint16_t);
        ++contract_report.decode_successes;
row_finished:
        guards(row); row->after_us=(uint32_t)sceKernelGetSystemTimeWide();
        if (contract_report.reason || ((row->stage&16) && row->output.finish)) break;
    }
finished:
    contract_report.phase=4; contract_report.operation=8;
    if (atrac>=0) invoke(sceAtracReleaseAtracID,atrac,0,0,0,0,&contract_report.release);
    if (fd>=0) invoke(sceIoClose,fd,0,0,0,0,&contract_report.close);
    contract_report.operation=0; contract_report.phase=5; contract_report.done=1;
    contract_finished();
    for (;;) { sceKernelDelayThread(100000); }
    return 0;
}
