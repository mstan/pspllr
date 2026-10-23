#ifndef HOST_PSPTHREADMAN_H
#define HOST_PSPTHREADMAN_H

#include <stdint.h>
#include <pspkernel.h>

#define PSP_THREAD_ATTR_USER 0x80000000u

typedef struct SceKernelThreadOptParam {
    SceSize size;
} SceKernelThreadOptParam;

typedef struct SceKernelThreadInfo {
    SceSize size;
    uint8_t opaque_psp_layout[100];
} SceKernelThreadInfo;

typedef int (*SceKernelCallbackFunction)(int arg1, int arg2, void *arg);

typedef struct SceKernelCallbackInfo {
    SceSize size;
    uint8_t opaque_psp_layout[52];
} SceKernelCallbackInfo;

SceUID sceKernelGetThreadId(void);
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry,
                             int initPriority, int stackSize, SceUInt attr,
                             SceKernelThreadOptParam *option);
int sceKernelStartThread(SceUID thread, SceSize arglen, void *argp);
int sceKernelWaitThreadEnd(SceUID thread, SceUInt *timeout);
int sceKernelDeleteThread(SceUID thread);
int sceKernelReferThreadStatus(SceUID thread, SceKernelThreadInfo *info);

int sceKernelCreateCallback(const char *name, SceKernelCallbackFunction func,
                            void *arg);
int sceKernelReferCallbackStatus(SceUID callback, SceKernelCallbackInfo *info);
int sceKernelDeleteCallback(SceUID callback);
int sceKernelNotifyCallback(SceUID callback, int arg2);
int sceKernelGetCallbackCount(SceUID callback);
int sceKernelCheckCallback(void);

#endif
