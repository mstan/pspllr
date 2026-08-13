#include <pspkernel.h>

PSP_MODULE_INFO("psprecomp_lifecycle", PSP_MODULE_USER | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

/* BSS only: the loader/lifecycle probe must carry no PSP import dependency. */
static volatile unsigned int lifecycle_sentinel;

int module_start(unsigned int args, void *argp)
{
    (void)args;
    (void)argp;
    lifecycle_sentinel = 0x4C494645U; /* "LIFE" */
    return 0;
}

int module_stop(unsigned int args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
