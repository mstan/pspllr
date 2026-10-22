/* SPDX-License-Identifier: MIT
 * Optional host controller transport. No guest memory or time is changed.
 * An aligned atomic word holds PSP buttons (16 bits), lx (8), ly (8).
 * The other words acknowledge the consumed sample and count existing latches.
 * Windows mapping lifetime belongs to the launcher and selected host build.
 */
#ifndef PSPRECOMP_CONTROLLER_CHANNEL_H
#define PSPRECOMP_CONTROLLER_CHANNEL_H
#include <stdint.h>
#include <stdlib.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
static HANDLE psp_pad_handle;
static volatile LONG *psp_pad_word;
static int psp_pad_open(int window) {
    const char *name = getenv("PSPRECOMP_CONTROLLER_MAP");
    if (!name || !*name) return 1;
    /* SDL window/skip handling remains owned by its existing input path. */
    if (window) return 0;
    psp_pad_handle = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
    if (!psp_pad_handle) return 0;
    psp_pad_word = (volatile LONG *)MapViewOfFile(psp_pad_handle,
        FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 3 * sizeof(LONG));
    if (!psp_pad_word) {
        CloseHandle(psp_pad_handle);
        psp_pad_handle = NULL;
        return 0;
    }
    return 1;
}
static void psp_pad_close(void) {
    if (psp_pad_word) UnmapViewOfFile((const void *)psp_pad_word);
    if (psp_pad_handle) CloseHandle(psp_pad_handle);
    psp_pad_word = NULL;
    psp_pad_handle = NULL;
}
static int psp_pad_sample(uint32_t *buttons, int *lx, int *ly) {
    if (!psp_pad_word) return 0;
    const uint32_t word = (uint32_t)InterlockedCompareExchange(psp_pad_word, 0, 0);
    *buttons |= word & 0xFFFFu;
    if (((word >> 16) & 0xFFu) != 128) *lx = (word >> 16) & 0xFFu;
    if ((word >> 24) != 128) *ly = word >> 24;
    InterlockedExchange(psp_pad_word + 1, (LONG)word);
    InterlockedIncrement(psp_pad_word + 2);
    return 1;
}
#else
static int psp_pad_open(int window) {
    (void)window;
    const char *name = getenv("PSPRECOMP_CONTROLLER_MAP");
    return !name || !*name;
}
static void psp_pad_close(void) { return; }
static int psp_pad_sample(uint32_t *buttons, int *lx, int *ly) {
    (void)buttons;
    (void)lx;
    (void)ly;
    return 0;
}
#endif
#endif
