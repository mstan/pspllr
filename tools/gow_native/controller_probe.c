/* SPDX-License-Identifier: MIT */
#include "controller_channel.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    uint32_t buttons = 0x20u;
    int x = 128, y = 0;
#ifdef _WIN32
    if (argc == 2 && !strcmp(argv[1], "--sample")) {
        buttons = 0;
        x = y = 128;
        if (!psp_pad_open(0) || !psp_pad_sample(&buttons, &x, &y)) return 20;
        psp_pad_close();
        return buttons == 0x8000u && x == 64 && y == 192 ? 0 : 21;
    }
    _putenv_s("PSPRECOMP_CONTROLLER_MAP", "");
#else
    (void)argc;
    (void)argv;
    unsetenv("PSPRECOMP_CONTROLLER_MAP");
#endif
    if (!psp_pad_open(0) || psp_pad_sample(&buttons, &x, &y) || buttons != 0x20u || x != 128 || y != 0) return 1;
    psp_pad_close();
#ifdef _WIN32
    char name[96];
    snprintf(name, sizeof(name), "Local\\PSPRecompControllerProbe_%lu", GetCurrentProcessId());
    _putenv_s("PSPRECOMP_CONTROLLER_MAP", name);
    if (psp_pad_open(0)) return 2;
    HANDLE owner = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 12, name);
    if (!owner) return 3;
    volatile LONG *word = (volatile LONG *)MapViewOfFile(owner, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 12);
    if (!word) return 4;
    InterlockedExchange(word, (LONG)0x80FF8000u);
    InterlockedExchange(word + 1, 0);
    InterlockedExchange(word + 2, 0);
    if (psp_pad_open(1)) return 11;
    if (!psp_pad_open(0) || !psp_pad_sample(&buttons, &x, &y)) return 5;
    if (buttons != 0x8020u || x != 255 || y != 0) return 6;
    if ((uint32_t)word[1] != 0x80FF8000u || word[2] != 1) return 12;
    InterlockedExchange(word, (LONG)0x80800000u);
    buttons = 0;
    x = y = 128;
    if (!psp_pad_sample(&buttons, &x, &y) || buttons || x != 128 || y != 128) return 7;
    psp_pad_close();
    UnmapViewOfFile((const void *)word);
    CloseHandle(owner);
    HANDLE leaked = OpenFileMappingA(FILE_MAP_READ, FALSE, name);
    if (leaked) { CloseHandle(leaked); return 8; }
    _putenv_s("PSPRECOMP_CONTROLLER_MAP", "");
#else
    setenv("PSPRECOMP_CONTROLLER_MAP", "unsupported-platform-channel", 1);
    if (psp_pad_open(0)) return 9;
    unsetenv("PSPRECOMP_CONTROLLER_MAP");
    if (!psp_pad_open(0)) return 10;
#endif
    return 0;
}
