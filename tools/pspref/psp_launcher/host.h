// SPDX-License-Identifier: MIT
#pragma once
struct PspLauncherHost {
    char memstick[4096]{},nand[4096]{};
    int input_source=0;  // auto, keyboard, gamepad, none
    int gamepad_index=0;
    bool xmb=false,nand_locked=false;
};
extern PspLauncherHost* pspllr_launcher_host;
