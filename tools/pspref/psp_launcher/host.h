// SPDX-License-Identifier: MIT
#pragma once
struct PspLauncherHost {
    char memstick[4096]{},nand[4096]{};
    int input_source=1;  // keyboard; wire values 0/2 are legacy, 3 none, 4 exact SDL device
    int gamepad_index=0;
    char controller_guid[33]{},controller_path[1025]{},controller_name[256]{};
    bool xmb=false,nand_locked=false;
};
extern PspLauncherHost* pspllr_launcher_host;
