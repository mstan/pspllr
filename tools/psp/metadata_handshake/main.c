#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspmoduleinfo.h>
#include <pspsysmem.h>

#include "build_id.h"

PSP_MODULE_INFO("psprecomp_metadata", PSP_MODULE_USER | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

/* CFW KUBridge user export; implemented by calling the authoritative kernel API. */
extern int kuKernelGetModel(void);

typedef struct __attribute__((packed)) MetadataRecord {
    unsigned char magic[8];
    unsigned int schema_version;
    unsigned int payload_version;
    int model;
    unsigned int devkit_version;
    unsigned char source_bundle_sha256[64];
    unsigned int record_size;
    unsigned int end_magic;
} MetadataRecord;

_Static_assert(sizeof(MetadataRecord) == 96, "metadata record layout changed");

static void copy_bytes(unsigned char *destination, const unsigned char *source,
                       unsigned int size)
{
    unsigned int index;

    for (index = 0; index < size; ++index) {
        destination[index] = source[index];
    }
}

int module_start(SceSize args, void *argp)
{
    static const unsigned char magic[8] = {
        'P', 'S', 'P', 'M', 'E', 'T', 'A', '3'
    };
    static const unsigned char source_bundle_sha256[65] =
        PSPRECOMP_METADATA_SOURCE_BUNDLE_SHA256;
    MetadataRecord record;
    int descriptor;
    int written;
    int closed;

    (void)args;
    (void)argp;

    copy_bytes(record.magic, magic, sizeof(record.magic));
    record.schema_version = 1;
    record.payload_version = PSPRECOMP_METADATA_PAYLOAD_VERSION_NUMBER;
    record.model = kuKernelGetModel();
    record.devkit_version = (unsigned int)sceKernelDevkitVersion();
    copy_bytes(record.source_bundle_sha256, source_bundle_sha256,
               sizeof(record.source_bundle_sha256));
    record.record_size = sizeof(record);
    record.end_magic = 0x33444E45U;

    descriptor = sceIoOpen("host0:/psprecomp_metadata_v3.bin",
                           PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0644);
    if (descriptor < 0) {
        return descriptor;
    }
    written = sceIoWrite(descriptor, &record, sizeof(record));
    closed = sceIoClose(descriptor);
    if (written != (int)sizeof(record)) {
        return written < 0 ? written : -1;
    }
    if (closed < 0) {
        return closed;
    }

    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
