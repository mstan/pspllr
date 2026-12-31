/* SPDX-License-Identifier: MIT */
/* The disc image inside a CHD, for pspllr_image.py: standard input is the CHD file, standard output is one line with
 * the image's size and then its bytes, one hunk in memory at a time. Reads DVD-type and raw CHDs (the bytes as they
 * are) and CD-type CHDs with a single data track (the 2048 user bytes of each sector). Exit 1 with a reason otherwise. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libchdr/chd.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#define CD_UNIT 2448u /* 2352 sector bytes and 96 subcode bytes */

static int fail(const char *reason) {
    fprintf(stderr, "%s\n", reason);
    return 1;
}

/* Where the user data of a data track's sector begins, or -1. */
static int user_data(const char *type) {
    static const struct { const char *name; int offset; } types[] = {
        {"MODE1", 0}, {"MODE1_RAW", 16}, {"MODE2_FORM1", 0}, {"MODE2_RAW", 24}};
    size_t i;
    for (i = 0; i < sizeof types / sizeof *types; ++i)
        if (!strcmp(type, types[i].name)) return types[i].offset;
    return -1;
}

int main(void) {
    chd_file *chd = NULL;
    const chd_header *header;
    chd_error error;
    uint64_t size, left;
    uint32_t hunk, unit, step = 0, offset = 0;
    uint8_t *data;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    error = chd_open_file(stdin, CHD_OPEN_READ, NULL, &chd);
    if (error == CHDERR_REQUIRES_PARENT) return fail("it needs another CHD, its parent");
    if (error != CHDERR_NONE) return fail(chd_error_string(error));
    header = chd_get_header(chd);
    if (!header->hunkbytes || !header->unitbytes || header->hunkbytes % header->unitbytes) return fail("invalid block size");
    size = header->logicalbytes;
    if (header->unitbytes == CD_UNIT) {
        char text[256] = "", other[256], type[32] = "";
        unsigned long track = 0, frames = 0;
        const char *found;
        if (chd_get_metadata(chd, CDROM_TRACK_METADATA2_TAG, 0, text, sizeof text - 1, NULL, NULL, NULL) != CHDERR_NONE &&
            chd_get_metadata(chd, CDROM_TRACK_METADATA_TAG, 0, text, sizeof text - 1, NULL, NULL, NULL) != CHDERR_NONE)
            return fail("no track list");
        if (chd_get_metadata(chd, CDROM_TRACK_METADATA2_TAG, 1, other, sizeof other, NULL, NULL, NULL) == CHDERR_NONE ||
            chd_get_metadata(chd, CDROM_TRACK_METADATA_TAG, 1, other, sizeof other, NULL, NULL, NULL) == CHDERR_NONE)
            return fail("more than one track");
        found = strstr(text, "FRAMES:");
        if (sscanf(text, "TRACK:%lu TYPE:%31s", &track, type) != 2 || !found || sscanf(found, "FRAMES:%lu", &frames) != 1 || user_data(type) < 0)
            return fail("not a data track");
        offset = (uint32_t)user_data(type);
        step = CD_UNIT;
        size = (uint64_t)frames * 2048;
        if ((uint64_t)frames * CD_UNIT > header->logicalbytes) return fail("the track is longer than the file");
    }
    data = malloc(header->hunkbytes);
    if (!data) return fail("out of memory");
    printf("%llu\n", (unsigned long long)size);
    for (hunk = 0, left = size; left && hunk < header->totalhunks; ++hunk) {
        error = chd_read(chd, hunk, data);
        if (error != CHDERR_NONE) return fail(chd_error_string(error));
        if (!step) {
            const size_t count = left < header->hunkbytes ? (size_t)left : header->hunkbytes;
            if (fwrite(data, 1, count, stdout) != count) return fail("the reader was stopped");
            left -= count;
        } else for (unit = 0; left && unit < header->hunkbytes; unit += step, left -= 2048)
            if (fwrite(data + unit + offset, 1, 2048, stdout) != 2048) return fail("the reader was stopped");
    }
    if (left) return fail("the image is incomplete");
    return fflush(stdout) ? fail("the reader was stopped") : 0;
}
