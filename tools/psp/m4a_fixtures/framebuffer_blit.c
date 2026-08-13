#include <pspkernel.h>

PSP_MODULE_INFO("psprecomp_fb_blit", PSP_MODULE_USER | PSP_MODULE_SINGLE_LOAD |
                PSP_MODULE_SINGLE_START, 1, 0);

/*
 * This is an intentionally CPU-only memory writer.  It does not program a
 * display register, wait for vblank/hblank, or request a buffer swap.  The
 * boundary function is a named observation point immediately after the final
 * store; a future display device decides what (if anything) that means.
 */
enum {
    PSPRECOMP_FRAMEBUFFER_ADDRESS = 0x04000000U,
    PSPRECOMP_FRAMEBUFFER_STRIDE_PIXELS = 512U,
    PSPRECOMP_FRAMEBUFFER_WIDTH_PIXELS = 480U,
    PSPRECOMP_FRAMEBUFFER_HEIGHT_LINES = 272U,
    PSPRECOMP_FRAMEBUFFER_FORMAT_ABGR8888 = 3U
};

void psprecomp_framebuffer_swap_boundary(void) __attribute__((noinline));

void psprecomp_framebuffer_swap_boundary(void)
{
    __asm__ volatile("" ::: "memory");
}

int module_start(unsigned int args, void *argp)
{
    volatile unsigned int *const framebuffer =
        (volatile unsigned int *)PSPRECOMP_FRAMEBUFFER_ADDRESS;
    unsigned int y;

    (void)args;
    (void)argp;

    for (y = 0; y < PSPRECOMP_FRAMEBUFFER_HEIGHT_LINES; ++y) {
        unsigned int x;
        for (x = 0; x < PSPRECOMP_FRAMEBUFFER_WIDTH_PIXELS; ++x) {
            /* ABGR8888 source convention; the fixture does not configure it. */
            framebuffer[y * PSPRECOMP_FRAMEBUFFER_STRIDE_PIXELS + x] =
                0xFF000000U | ((x & 0xFFU) << 16) | ((y & 0xFFU) << 8) |
                ((x ^ y) & 0xFFU);
        }
    }

    psprecomp_framebuffer_swap_boundary();
    return 0;
}

int module_stop(unsigned int args, void *argp)
{
    (void)args;
    (void)argp;
    return 0;
}
