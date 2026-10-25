/* SPDX-License-Identifier: MIT
 * Authored legacy kernel-NID callers for the selected adopted implementation.
 * Original 6.61 reference uses its published 6.60 aliases; comparison records
 * the explicit mapping. SDK supplies only the ordinary import encoding.
 */
#include <pspimport.s>
IMPORT_START "SysMemForKernel",0x00090000
IMPORT_FUNC "SysMemForKernel",0x237DBD4F,sceKernelAllocPartitionMemory
IMPORT_FUNC "SysMemForKernel",0xB6D61D02,sceKernelFreePartitionMemory
IMPORT_FUNC "SysMemForKernel",0x9D9A5BA1,sceKernelGetBlockHeadAddr
IMPORT_FUNC "SysMemForKernel",0x9697CD32,sceKernelPartitionTotalFreeMemSize
IMPORT_FUNC "SysMemForKernel",0xE6581468,sceKernelPartitionMaxFreeMemSize
IMPORT_FUNC "SysMemForKernel",0x07C586A1,sceKernelGetModel
