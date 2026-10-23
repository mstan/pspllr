#ifndef HOST_PSPKERNEL_H
#define HOST_PSPKERNEL_H

#include <stdint.h>

typedef int32_t SceUID;
typedef uint32_t SceSize;
typedef uint32_t SceUInt;
typedef int (*SceKernelThreadEntry)(SceSize args, void *argp);

#endif
