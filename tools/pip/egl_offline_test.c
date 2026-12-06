/* Host-only GLES2 pbuffer test. It has no DirectFB, CMA, VDEC, or TV API. */
#include "pip.h"

#include <stdio.h>

int main(void)
{
    int result = pip_renderer_egl_offline_self_test();

    if (result == PIP_ERR_UNAVAILABLE) {
        puts("offline GLES2 test skipped: no host EGL pbuffer implementation");
        return 0;
    }
    if (result != PIP_OK) {
        fprintf(stderr, "offline GLES2 I420 renderer test failed: %d\n", result);
        return 1;
    }
    puts("offline GLES2 I420-to-RGB renderer test passed");
    return 0;
}
