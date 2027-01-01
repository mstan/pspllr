// SPDX-License-Identifier: MIT
// Delegate to the platform. Its -1 result activates recomp-ui's SD browser.
#include "launcher_files.h"
#include "recomp_platform.h"

bool launcher_native_file_picker_available(void) { return false; }
int launcher_try_pick_file(const char *title, const char *const *patterns, int count,
                           const char *description, char *out, size_t size) {
    return rp_pick_file(title, patterns, count, out, size);
}
int launcher_try_pick_folder_in(const char *title, const char *start, char *out, size_t size) {
    return -1;
}
int launcher_try_pick_folder(const char *title, char *out, size_t size) {
    return launcher_try_pick_folder_in(title, NULL, out, size);
}
int launcher_try_pick_save_file(const char *title, const char *const *patterns, int count,
                                const char *description, char *out, size_t size) {
    return -1;
}
bool launcher_pick_rom(char *out, size_t size) { return false; }
bool launcher_pick_folder(const char *title, char *out, size_t size) { return false; }
bool launcher_pick_file(const char *title, const char *const *patterns, int count,
                        const char *description, char *out, size_t size) {
    return launcher_try_pick_file(title, patterns, count, description, out, size) == 1;
}
bool launcher_pick_save_file(const char *title, const char *const *patterns, int count,
                             const char *description, char *out, size_t size) { return false; }
bool launcher_file_picker_selftest(void) { return false; }
