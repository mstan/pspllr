/* Host lifecycle test for the command-17 destination probe module. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PSPRECOMP_K17_DEST_HOST_TEST 1
#include "main.c"

#define REQUIRE(expression)                                                \
    do {                                                                    \
        if (!(expression)) {                                                \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,       \
                    #expression);                                          \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

struct MockState {
    uint32_t service_calls;
    uint32_t writeback_calls;
    uint32_t invalidate_calls;
    uint32_t open_calls;
    uint32_t write_calls;
    uint32_t close_calls;
    uint32_t open_before_service;
    int descriptor;
    unsigned int write_size;
    unsigned char written[PSPRECOMP_K17_RECORD_SIZE];
    char path[128];
};

static struct MockState mock;

int sceKernelGetModuleIdByAddress(const void *address)
{
    (void)address;
    return 0x0405EF77;
}

void sceKernelDcacheWritebackInvalidateRange(const void *address,
                                             unsigned int size)
{
    REQUIRE(address != NULL && size == PSPRECOMP_K17_BUFFER_SIZE);
    mock.writeback_calls++;
}

void sceKernelDcacheInvalidateRange(const void *address, unsigned int size)
{
    REQUIRE(address != NULL && size == PSPRECOMP_K17_BUFFER_SIZE);
    mock.invalidate_calls++;
}

int sceUtilsBufferCopyWithRange(void *outbuff, int outsize, void *inbuff,
                                int insize, int cmd)
{
    const uint32_t operation = mock.service_calls % 4u;
    REQUIRE(inbuff != NULL && insize == (int)PSPRECOMP_K17_INPUT_SIZE);
    REQUIRE(cmd == (int)PSPRECOMP_K17_COMMAND);
    REQUIRE(mock.open_calls == 1u);
    mock.open_before_service++;
    if (operation & 1u) {
        REQUIRE(outbuff != NULL && outsize == (int)PSPRECOMP_K17_INPUT_SIZE);
    } else {
        REQUIRE(outbuff == NULL && outsize == 0);
    }
    mock.service_calls++;
    return operation >= 2u ? 5 : 0;
}

int sceIoOpen(const char *path, int flags, int mode)
{
    REQUIRE(flags == (PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL));
    REQUIRE(mode == 0666);
    mock.open_calls++;
    snprintf(mock.path, sizeof(mock.path), "%s", path);
    mock.descriptor = 17;
    return mock.descriptor;
}

int sceIoWrite(int descriptor, const void *data, unsigned int size)
{
    REQUIRE(descriptor == mock.descriptor);
    REQUIRE(size == PSPRECOMP_K17_RECORD_SIZE);
    mock.write_calls++;
    mock.write_size = size;
    memcpy(mock.written, data, size);
    return (int)size;
}

int sceIoClose(int descriptor)
{
    REQUIRE(descriptor == mock.descriptor);
    mock.close_calls++;
    return 0;
}

int main(void)
{
    memset(&mock, 0, sizeof(mock));
    REQUIRE(module_stop(0u, (void *)0) == 0);
    REQUIRE(module_start(0u, (void *)0) == 0);
    REQUIRE(module_stop(0u, (void *)0) == 0);
    REQUIRE(mock.open_calls == 1u && mock.write_calls == 1u &&
            mock.close_calls == 1u && mock.service_calls == 8u &&
            mock.open_before_service == 8u);
    REQUIRE(mock.writeback_calls == 16u && mock.invalidate_calls == 16u);
    REQUIRE(mock.write_size == PSPRECOMP_K17_RECORD_SIZE);
    REQUIRE(strcmp(mock.path,
                   "host0:/psprecomp_kirk_cmd17_destination_v1.bin") == 0);
    REQUIRE(record.magic0 == K17_MAGIC0 && record.magic1 == K17_MAGIC1 &&
            record.row_count == PSPRECOMP_K17_ROW_COUNT &&
            record.issued_service_calls == PSPRECOMP_K17_ROW_COUNT &&
            record.tail_record_size_bytes == PSPRECOMP_K17_RECORD_SIZE &&
            record.end_magic == K17_END_MAGIC);
    REQUIRE(record.rows[0].service_result == 0 &&
            record.rows[1].service_result == 0 &&
            record.rows[2].service_result == 5 &&
            record.rows[3].service_result == 5 &&
            record.rows[4].service_result == 0 &&
            record.rows[5].service_result == 0 &&
            record.rows[6].service_result == 5 &&
            record.rows[7].service_result == 5);
    printf("KIRK command-17 destination lifecycle: all checks passed\n");
    return 0;
}
