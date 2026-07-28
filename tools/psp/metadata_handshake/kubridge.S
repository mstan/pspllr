    .set noreorder

#include "pspimport.s"

    /* User-mode CFW bridge. 0x24331850 is kuKernelGetModel's stable NID. */
    IMPORT_START "KUBridge",0x40000000
    IMPORT_FUNC  "KUBridge",0x24331850,kuKernelGetModel
