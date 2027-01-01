// SPDX-License-Identifier: MIT
// A Switch application cannot execute an external curl. Expose no search
// path to recomp-ui's desktop cover downloader. Local cover art still works.
#include <stdlib.h>
#include <string.h>
static inline char *switch_cover_environment(const char *name) {
    return !strcmp(name, "PATH") ? NULL : getenv(name);
}
#define getenv switch_cover_environment
