#pragma once
#include <cstddef>
extern "C" {
typedef int SceUID; typedef unsigned SceSize;
typedef enum { SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW = 0x0C80D060 } SceKernelMemBlockType;
SceUID sceKernelAllocMemBlock(const char *, SceKernelMemBlockType, SceSize, void *);
int sceKernelGetMemBlockBase(SceUID, void **);
int sceKernelFreeMemBlock(SceUID);
}
